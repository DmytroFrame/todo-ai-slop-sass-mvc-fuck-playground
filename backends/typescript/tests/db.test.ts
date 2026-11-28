// The SQLite drivers of both runtimes (bun:sqlite, node:sqlite) behind the shared
// SqliteDatabase: parameters, booleans, changes, unique violations, the transaction gate.

import { describe, expect, test } from "bun:test";
import { mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { bunDrivers } from "../src/core/db/drivers/bun";
import { nodeDrivers } from "../src/core/db/drivers/node";
import { isUniqueViolation, num, type DbDrivers } from "../src/core/db";

const dir = mkdtempSync(join(tmpdir(), "taskly-db-test-"));

for (const drivers of [bunDrivers, nodeDrivers] satisfies DbDrivers[]) {
  describe(`sqlite: ${drivers.name}`, () => {
    test("queries, transactions and the gate", async () => {
      const db = drivers.sqlite(`sqlite:///${join(dir, `${drivers.name.replace(/\W+/g, "_")}.sqlite3`)}`);
      try {
        await db.script("CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT UNIQUE NOT NULL, done INTEGER NOT NULL)");
        expect(await db.run("INSERT INTO t (name, done) VALUES ($1, @BOOL($2))", ["a", true])).toBe(1);
        expect(await db.run("INSERT INTO t (name, done) VALUES ($2, $1)", [false, "b"])).toBe(1);
        expect(await db.all("SELECT name, done FROM t ORDER BY id")).toEqual([
          { name: "a", done: 1 },
          { name: "b", done: 0 },
        ]);
        expect(await db.one("SELECT name FROM t WHERE name @ILIKE($1)", ["%A%"])).toEqual({ name: "a" });
        expect(await db.one("SELECT name FROM t WHERE id = $1", [99])).toBeUndefined();
        const dup = await db.run("INSERT INTO t (name, done) VALUES ($1, 0)", ["a"]).catch((e) => e);
        expect(isUniqueViolation(dup)).toBe(true);

        // A statement issued while a transaction is open waits for it, and a failed one rolls back.
        const order: string[] = [];
        let release!: () => void;
        const tx = db.transaction(async (t) => {
          await t.run("INSERT INTO t (name, done) VALUES ($1, 0)", ["c"]);
          order.push("tx write");
          await new Promise<void>((r) => (release = r));
          order.push("tx commit");
        });
        await Bun.sleep(1);
        const outside = db.one<{ n: number }>("SELECT count(*) AS n FROM t").then((r) => (order.push("outside"), num(r!.n)));
        await Bun.sleep(5);
        release();
        await tx;
        expect(await outside).toBe(3);
        expect(order).toEqual(["tx write", "tx commit", "outside"]);
        await expect(
          db.transaction(async (t) => {
            await t.run("DELETE FROM t");
            throw new Error("abort");
          }),
        ).rejects.toThrow("abort");
        expect(num((await db.one("SELECT count(*) AS n FROM t"))!.n)).toBe(3);
      } finally {
        await db.close();
      }
    });
  });
}
