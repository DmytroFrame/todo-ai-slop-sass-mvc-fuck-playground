import type { Engine } from "./dialect";

export type Param = string | number | boolean | null;
export type Row = Record<string, unknown>;

/** Runs SQL written with the portable markers (dialect.ts) and $1, $2… parameters. */
export interface Executor {
  readonly engine: Engine;
  all<T extends Row = Row>(sql: string, params?: Param[]): Promise<T[]>;
  one<T extends Row = Row>(sql: string, params?: Param[]): Promise<T | undefined>;
  /** Rows changed by INSERT/UPDATE/DELETE. */
  run(sql: string, params?: Param[]): Promise<number>;
  /** A multi-statement script, verbatim: no markers, no parameters (migrations). */
  script(sql: string): Promise<void>;
}

export interface Database extends Executor {
  /** A write transaction; SQLite takes the write lock up front (BEGIN IMMEDIATE). */
  transaction<T>(fn: (tx: Executor) => Promise<T>): Promise<T>;
  close(): Promise<void>;
}

/** How a runtime opens each engine (src/core/db/drivers). Injected, so the Node
 * bundle never imports bun:* modules. */
export interface DbDrivers {
  /** For logs: which clients these are. */
  name: string;
  postgres(url: string, poolSize: number): Database;
  sqlite(url: string): Database;
}

/** PostgreSQL returns BIGINT as text and booleans as booleans; SQLite returns 0/1. */
export const num = (v: unknown): number => (typeof v === "number" ? v : Number(v));
export const bool = (v: unknown): boolean => v === true || v === 1 || v === "1" || v === "t";
export const text = (v: unknown): string | null => (v === null || v === undefined ? null : String(v));

/** Unique violation on either engine. */
export function isUniqueViolation(err: unknown): boolean {
  const e = err as { code?: string; errno?: string; message?: string } | null;
  if (!e) return false;
  return e.errno === "23505" || e.code === "23505" || e.code === "SQLITE_CONSTRAINT_UNIQUE" ||
    /UNIQUE constraint failed|duplicate key value/.test(e.message ?? "");
}
