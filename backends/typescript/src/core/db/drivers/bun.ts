// Database drivers built into Bun: Bun.SQL (PostgreSQL, pooled) and bun:sqlite.
// Imported only by the Bun entry points (src/runtime/bun-*.ts).

import { SQL } from "bun";
import { Database as BunSqlite } from "bun:sqlite";
import { PgDatabase, type PgConnection, type PgPool } from "../postgres";
import { SqliteDatabase, sqlitePath, type SqliteConnection } from "../sqlite";
import type { DbDrivers, Param, Row } from "../types";

type Client = InstanceType<typeof SQL>;

function connection(client: Client): PgConnection {
  return {
    async query(text: string, params: Param[]) {
      const result = await client.unsafe(text, params);
      return { rows: result as unknown as Row[], count: (result as unknown as { count?: number }).count ?? 0 };
    },
    async script(text: string) {
      await client.unsafe(text); // no parameters: the simple query protocol, several statements
    },
  };
}

function pool(url: string, max: number): PgPool {
  // TimeZone is a startup parameter PgBouncer passes on; the servers default to UTC too.
  const client = new SQL({ url, max, idleTimeout: 60, connection: { TimeZone: "UTC" } });
  return {
    ...connection(client),
    begin: <T>(fn: (tx: PgConnection) => Promise<T>) =>
      client.begin((tx) => fn(connection(tx as unknown as Client))) as Promise<T>,
    close: () => client.close(),
  };
}

export const bunDrivers: DbDrivers = {
  name: "Bun.SQL + bun:sqlite",
  postgres: (url, max) => new PgDatabase(pool(url, max)),
  sqlite: (url) => new SqliteDatabase(new BunSqlite(sqlitePath(url), { create: true }) as unknown as SqliteConnection),
};
