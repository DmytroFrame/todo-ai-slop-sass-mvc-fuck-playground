// SQLite behind the Database interface, over a synchronous connection: bun:sqlite on
// Bun, node:sqlite on Node (src/core/db/drivers). One connection for the process
// (JavaScript runs on one thread). Statements are synchronous; a transaction spans
// awaits, so while one is open every other statement waits for it — otherwise it
// would run inside it.

import { timed } from "../http/context";
import { expand } from "./dialect";
import type { Database, Executor, Param, Row } from "./types";

export type Bindings = Record<string, string | number | null>;

/** The part of bun:sqlite's and node:sqlite's APIs this module uses. */
export interface SqliteStatement {
  all(bindings: Bindings): unknown[];
  run(bindings: Bindings): { changes: number | bigint };
}

export interface SqliteConnection {
  exec(sql: string): void;
  prepare(sql: string): SqliteStatement;
  close(): void;
}

/** sqlite:///path/to/file → /path/to/file */
export const sqlitePath = (url: string) => url.slice("sqlite://".length);

/** Lets one transaction at a time run; other statements wait while one is open. */
export class Gate {
  private tail: Promise<void> = Promise.resolve();
  private open = false;

  /** Resolves when no transaction is open. */
  async idle(): Promise<void> {
    while (this.open) await this.tail;
  }

  async exclusive<T>(fn: () => Promise<T>): Promise<T> {
    const previous = this.tail;
    let release!: () => void;
    this.tail = new Promise((r) => (release = r));
    await previous;
    this.open = true;
    try {
      return await fn();
    } finally {
      this.open = false;
      release();
    }
  }
}

export class SqliteDatabase implements Database, Executor {
  readonly engine = "sqlite" as const;
  private readonly statements = new Map<string, { stmt: SqliteStatement; params: number[] }>();
  private readonly gate = new Gate();
  private readonly inner: Executor;

  constructor(private readonly db: SqliteConnection) {
    // WAL: readers never block the writer; journal_size_limit: truncate the WAL after a checkpoint.
    db.exec(
      "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL; PRAGMA foreign_keys = ON; " +
        "PRAGMA busy_timeout = 10000; PRAGMA journal_size_limit = 67108864;",
    );
    // Statements of the open transaction bypass the gate.
    this.inner = {
      engine: "sqlite",
      all: async <T extends Row>(sql: string, params?: Param[]) => this.exec<T>(sql, params, "all") as Promise<T[]>,
      one: async <T extends Row>(sql: string, params?: Param[]) => ((await this.exec<T>(sql, params, "all")) as T[])[0],
      run: async (sql: string, params?: Param[]) => this.exec(sql, params, "run") as Promise<number>,
      script: async (sql: string) => void this.db.exec(sql),
    };
  }

  private prepared(text: string) {
    let entry = this.statements.get(text);
    if (!entry) {
      const sql = expand(text, "sqlite");
      const params = [...new Set([...sql.matchAll(/\$(\d+)/g)].map((m) => Number(m[1])))];
      entry = { stmt: this.db.prepare(sql), params };
      this.statements.set(text, entry);
    }
    return entry;
  }

  private exec<T>(text: string, params: Param[] = [], mode: "all" | "run"): Promise<T[] | number> {
    return timed("db", async () => {
      const { stmt, params: used } = this.prepared(text);
      const bindings: Bindings = {};
      for (const n of used) {
        const v = params[n - 1] ?? null;
        bindings[`$${n}`] = typeof v === "boolean" ? (v ? 1 : 0) : v;
      }
      if (mode === "run") return Number(stmt.run(bindings).changes);
      return stmt.all(bindings) as T[];
    });
  }

  async all<T extends Row = Row>(sql: string, params?: Param[]): Promise<T[]> {
    await this.gate.idle();
    return this.inner.all<T>(sql, params);
  }

  async one<T extends Row = Row>(sql: string, params?: Param[]): Promise<T | undefined> {
    await this.gate.idle();
    return this.inner.one<T>(sql, params);
  }

  async run(sql: string, params?: Param[]): Promise<number> {
    await this.gate.idle();
    return this.inner.run(sql, params);
  }

  async script(sql: string): Promise<void> {
    await this.gate.idle();
    return this.inner.script(sql);
  }

  transaction<T>(fn: (tx: Executor) => Promise<T>): Promise<T> {
    return this.gate.exclusive(async () => {
      this.db.exec("BEGIN IMMEDIATE");
      try {
        const result = await fn(this.inner);
        this.db.exec("COMMIT");
        return result;
      } catch (err) {
        this.db.exec("ROLLBACK");
        throw err;
      }
    });
  }

  async close(): Promise<void> {
    this.db.close();
  }
}
