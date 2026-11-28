// Database drivers for Node.js: postgres.js (PostgreSQL, pooled) and node:sqlite
// (built into Node 24). Imported only by the Node entry point (src/runtime/node-express.ts);
// they also run on Bun, which is how the unit tests exercise them.

import { DatabaseSync } from "node:sqlite";
import postgres from "postgres";
import { PgDatabase, type PgConnection, type PgPool } from "../postgres";
import { SqliteDatabase, sqlitePath, type SqliteConnection } from "../sqlite";
import type { DbDrivers, Param, Row } from "../types";

type Sql = postgres.Sql | postgres.TransactionSql;

function connection(sql: Sql): PgConnection {
  return {
    async query(text: string, params: Param[]) {
      const result = await sql.unsafe(text, params);
      return { rows: result as unknown as Row[], count: result.count ?? 0 };
    },
    async script(text: string) {
      await sql.unsafe(text, [], { simple: true }); // several statements, no parameters
    },
  };
}

function pool(url: string, max: number): PgPool {
  const sql = postgres(url, {
    max,
    idle_timeout: 60,
    connection: { TimeZone: "UTC" }, // a startup parameter, like Bun.SQL's
    onnotice: () => {}, // "relation already exists, skipping" and the like
  });
  return {
    ...connection(sql),
    begin: <T>(fn: (tx: PgConnection) => Promise<T>) => sql.begin((tx) => fn(connection(tx))) as Promise<T>,
    close: () => sql.end({ timeout: 5 }),
  };
}

export function openNodeSqlite(url: string): SqliteDatabase {
  return new SqliteDatabase(new DatabaseSync(sqlitePath(url)) as unknown as SqliteConnection);
}

export const nodeDrivers: DbDrivers = {
  name: "postgres.js + node:sqlite",
  postgres: (url, max) => new PgDatabase(pool(url, max)),
  sqlite: openNodeSqlite,
};
