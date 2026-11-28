// Opens the configured databases and decides where each read goes
// (spec/README.md, "Read replicas").

import type { Config } from "../../config";
import { current } from "../http/context";
import { PgDatabase } from "./postgres";
import { SqliteDatabase } from "./sqlite";
import type { Database, Executor } from "./types";

export * from "./types";

export function openDatabase(url: string, poolSize: number): Database {
  return url.startsWith("sqlite:///") ? SqliteDatabase.open(url) : PgDatabase.open(url, poolSize);
}

const WRITE_SLOTS = 65536;

export class Databases {
  /** Unix time of each user's last write, by id modulo the length. Sharing a slot only
   * sends another user's reads to the primary as well. */
  private readonly lastWrite = new Float64Array(WRITE_SLOTS);

  constructor(
    /** Every write, and reads that must see them. */
    readonly primary: Database,
    readonly replica: Database | null,
    private readonly readAfterWriteSecs: number,
  ) {}

  static open(config: Config, opts: { replicas: boolean }): Databases {
    const primary = openDatabase(config.databaseUrl, config.dbPoolSize);
    const replica = opts.replicas && config.databaseReadUrl ? openDatabase(config.databaseReadUrl, config.dbPoolSize) : null;
    return new Databases(primary, replica, config.readAfterWriteSecs);
  }

  /** Where this request reads `userId`'s data: a replica during GET/HEAD, unless the
   * user wrote in the last READ_AFTER_WRITE_SECONDS (read-your-writes). */
  reader(userId?: number): Executor {
    if (!this.replica || !current()?.reading) return this.primary;
    if (userId !== undefined && Date.now() / 1000 - this.lastWrite[userId % WRITE_SLOTS]! < this.readAfterWriteSecs) {
      return this.primary;
    }
    return this.replica;
  }

  noteWrite(userId: number) {
    if (this.replica) this.lastWrite[userId % WRITE_SLOTS] = Date.now() / 1000;
  }

  async close() {
    await Promise.all([this.primary.close(), this.replica?.close()]);
  }
}
