// /api/v1/sessions: the caller's sessions (devices).

import { Elysia } from "elysia";
import type { Container } from "../../container";
import { num, type Row } from "../../core/db";
import { ApiError } from "../../core/errors";
import { parseId } from "../../core/http/params";
import { json, noContent, withCookie } from "../../core/http/respond";
import { handle } from "../../core/http/route";

export const SESSION_COLUMNS =
  "s.id, @TS(s.created_at) AS created_at, @TS(s.last_used_at) AS last_used_at, " +
  "@TS(@PLUS(s.last_used_at, '365 days')) AS expires_at, s.user_agent, s.ip";

export const sessionJson = (r: Row) => ({
  id: num(r.id),
  created_at: String(r.created_at),
  last_used_at: String(r.last_used_at),
  expires_at: String(r.expires_at),
  user_agent: String(r.user_agent),
  ip: String(r.ip),
});

export function sessionRoutes(c: Container) {
  const db = c.dbs.primary;

  return new Elysia({ prefix: "/api/v1/sessions" })
    .get(
      "",
      handle(async ({ request }) => {
        const { user, sessionId } = await c.auth.session(request);
        await c.sessions.purgeExpired(db, user.id); // a write: list from the primary too
        const rows = await db.all(
          `SELECT ${SESSION_COLUMNS} FROM sessions s WHERE s.user_id = $1 ORDER BY s.last_used_at DESC, s.id DESC`,
          [user.id],
        );
        return json({ results: rows.map((r) => ({ ...sessionJson(r), current: num(r.id) === sessionId })) });
      }),
    )
    .delete(
      "",
      handle(async ({ request, query }) => {
        const { user, sessionId } = await c.auth.session(request);
        const raw = query.keep_current;
        if (raw !== undefined && !["true", "1", "false", "0"].includes(raw)) {
          throw new ApiError(400, "keep_current must be true or false.");
        }
        const keepCurrent = raw === "true" || raw === "1";
        const deleted = keepCurrent
          ? await db.run("DELETE FROM sessions WHERE user_id = $1 AND id <> $2", [user.id, sessionId])
          : await db.run("DELETE FROM sessions WHERE user_id = $1", [user.id]);
        const res = json({ deleted });
        return keepCurrent ? res : withCookie(res, c.sessions.cookie(null));
      }),
    )
    .delete(
      "/current",
      handle(async ({ request }) => {
        const { sessionId } = await c.auth.session(request);
        await db.run("DELETE FROM sessions WHERE id = $1", [sessionId]);
        return withCookie(noContent(), c.sessions.cookie(null));
      }),
    )
    .delete(
      "/:id",
      handle(async ({ request, params }) => {
        const { user, sessionId } = await c.auth.session(request);
        const id = parseId(params.id);
        if ((await db.run("DELETE FROM sessions WHERE id = $1 AND user_id = $2", [id, user.id])) === 0) throw ApiError.notFound();
        return id === sessionId ? withCookie(noContent(), c.sessions.cookie(null)) : noContent();
      }),
    );
}
