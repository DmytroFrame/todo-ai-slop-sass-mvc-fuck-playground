// Path and query parameters.

import { ApiError } from "../errors";

/** A positive integer path id; anything else is a 404. */
export function parseId(raw: string | undefined): number {
  const id = raw && /^\d{1,18}$/.test(raw) ? Number(raw) : 0;
  if (!Number.isSafeInteger(id) || id <= 0) throw ApiError.notFound();
  return id;
}

/** Escape LIKE metacharacters and wrap in %…%: a plain substring match. */
export function likePattern(q: string): string {
  return `%${q.replace(/[%_\\]/g, (c) => `\\${c}`)}%`;
}

function queryInt(query: Record<string, string | undefined>, name: string, fallback: number, min: number, max: number) {
  const raw = query[name];
  if (raw === undefined) return fallback;
  if (!/^-?\d+$/.test(raw)) throw new ApiError(400, "limit and offset must be integers.");
  return Math.min(max, Math.max(min, Number(raw)));
}

/** limit (default 50, clamped to 1..100) and offset. */
export function paging(query: Record<string, string | undefined>) {
  return { limit: queryInt(query, "limit", 50, 1, 100), offset: queryInt(query, "offset", 0, 0, 1_000_000_000) };
}
