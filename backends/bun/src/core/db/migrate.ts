// Migration runner for spec/db/migrations/<engine>; protocol in spec/db/schema.md,
// "Migrations": a lock, checksums of applied files, all pending files in one transaction.

import { createHash } from "node:crypto";
import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";
import type { Database } from "./types";

const FILE = /^(\d{4})_([a-z0-9_]+)\.sql$/;

export interface Migration {
  version: number;
  name: string;
  sql: string;
  checksum: string;
}

export function loadMigrations(specDir: string, engine: "postgres" | "sqlite"): Migration[] {
  const dir = join(specDir, "db", "migrations", engine);
  return readdirSync(dir)
    .filter((f) => f.endsWith(".sql"))
    .sort()
    .map((file) => {
      const m = FILE.exec(file);
      if (!m) throw new Error(`bad migration file name: ${file}`);
      const bytes = readFileSync(join(dir, file));
      return {
        version: Number(m[1]),
        name: m[2]!,
        sql: bytes.toString("utf8"),
        checksum: createHash("sha256").update(bytes).digest("hex"),
      };
    });
}

/** Applies pending migrations; returns the names applied. */
export async function migrate(db: Database, migrations: Migration[]): Promise<string[]> {
  const pg = db.engine === "postgres";
  return db.transaction(async (tx) => {
    if (pg) await tx.one("SELECT pg_advisory_xact_lock(727274)");
    await tx.script(
      pg
        ? `CREATE TABLE IF NOT EXISTS schema_migrations (
             version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,
             applied_at TIMESTAMPTZ NOT NULL DEFAULT now())`
        : `CREATE TABLE IF NOT EXISTS schema_migrations (
             version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,
             applied_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now')))`,
    );
    const applied: string[] = [];
    for (const m of migrations) {
      const row = await tx.one<{ checksum: string }>("SELECT checksum FROM schema_migrations WHERE version = $1", [m.version]);
      if (row) {
        if (row.checksum !== m.checksum) {
          throw new Error(`migration ${String(m.version).padStart(4, "0")}_${m.name} was edited after being applied (checksum mismatch)`);
        }
        continue;
      }
      await tx.script(m.sql);
      await tx.run("INSERT INTO schema_migrations (version, name, checksum) VALUES ($1, $2, $3)", [m.version, m.name, m.checksum]);
      applied.push(`${String(m.version).padStart(4, "0")}_${m.name}`);
    }
    return applied;
  });
}
