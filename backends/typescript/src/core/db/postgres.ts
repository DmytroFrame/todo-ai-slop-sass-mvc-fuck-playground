// PostgreSQL behind the Database interface, over any pooled client that can send a
// query with $n parameters, a multi-statement script and a transaction. The runtime
// picks the client (src/core/db/drivers): Bun.SQL on Bun, postgres.js on Node.

import { timed } from "../http/context";
import { expand } from "./dialect";
import type { Database, Executor, Param, Row } from "./types";

/** One connection (or the pool, which picks one per query). */
export interface PgConnection {
  /** Extended protocol, one statement with $1, $2… parameters. */
  query(text: string, params: Param[]): Promise<{ rows: Row[]; count: number }>;
  /** Simple protocol: several statements, no parameters (migrations). */
  script(text: string): Promise<void>;
}

export interface PgPool extends PgConnection {
  /** BEGIN … COMMIT on one connection, ROLLBACK if `fn` throws. */
  begin<T>(fn: (tx: PgConnection) => Promise<T>): Promise<T>;
  close(): Promise<void>;
}

const expanded = new Map<string, string>();

function sql(text: string) {
  let out = expanded.get(text);
  if (out === undefined) {
    out = expand(text, "postgres");
    expanded.set(text, out);
  }
  return out;
}

class PgExecutor implements Executor {
  readonly engine = "postgres" as const;

  constructor(private readonly conn: PgConnection) {}

  async all<T extends Row = Row>(text: string, params: Param[] = []): Promise<T[]> {
    const { rows } = await timed("db", () => this.conn.query(sql(text), params));
    return rows as T[];
  }

  async one<T extends Row = Row>(text: string, params: Param[] = []): Promise<T | undefined> {
    return (await this.all<T>(text, params))[0];
  }

  async run(text: string, params: Param[] = []): Promise<number> {
    const { count } = await timed("db", () => this.conn.query(sql(text), params));
    return count;
  }

  async script(text: string): Promise<void> {
    await timed("db", () => this.conn.script(text));
  }
}

export class PgDatabase extends PgExecutor implements Database {
  constructor(private readonly pool: PgPool) {
    super(pool);
  }

  transaction<T>(fn: (tx: Executor) => Promise<T>): Promise<T> {
    return this.pool.begin((tx) => fn(new PgExecutor(tx)));
  }

  close(): Promise<void> {
    return this.pool.close();
  }
}
