// PostgreSQL through Bun's built-in client (Bun.SQL), pooled.

import { SQL } from "bun";
import { timed } from "../http/context";
import { expand } from "./dialect";
import type { Database, Executor, Param, Row } from "./types";

type Client = InstanceType<typeof SQL>;

class PgExecutor implements Executor {
  readonly engine = "postgres" as const;
  private static cache = new Map<string, string>();

  constructor(protected readonly client: Client) {}

  protected sql(text: string) {
    let out = PgExecutor.cache.get(text);
    if (out === undefined) {
      out = expand(text, "postgres");
      PgExecutor.cache.set(text, out);
    }
    return out;
  }

  async all<T extends Row = Row>(text: string, params: Param[] = []): Promise<T[]> {
    const rows = await timed("db", () => this.client.unsafe(this.sql(text), params));
    return rows as unknown as T[];
  }

  async one<T extends Row = Row>(text: string, params: Param[] = []): Promise<T | undefined> {
    return (await this.all<T>(text, params))[0];
  }

  async run(text: string, params: Param[] = []): Promise<number> {
    const result = await timed("db", () => this.client.unsafe(this.sql(text), params));
    return (result as unknown as { count: number }).count ?? 0;
  }

  async script(text: string): Promise<void> {
    await timed("db", () => this.client.unsafe(text)); // simple query protocol: several statements
  }
}

export class PgDatabase extends PgExecutor implements Database {
  static open(url: string, max: number): PgDatabase {
    // TimeZone is a startup parameter PgBouncer passes on; the servers default to UTC too.
    const client = new SQL({ url, max, idleTimeout: 60, connection: { TimeZone: "UTC" } });
    return new PgDatabase(client);
  }

  transaction<T>(fn: (tx: Executor) => Promise<T>): Promise<T> {
    return this.client.begin((tx) => fn(new PgExecutor(tx as unknown as Client))) as Promise<T>;
  }

  async close(): Promise<void> {
    await this.client.close();
  }
}
