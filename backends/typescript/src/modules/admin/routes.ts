// /api/v1/admin/*: every user and session. Listings read from a replica when there is
// one (they may lag by the replication delay).

import { Elysia } from "elysia";
import type { Container } from "../../container";
import { num, text } from "../../core/db";
import { ApiError } from "../../core/errors";
import { likePattern, paging, parseId } from "../../core/http/params";
import { json, noContent } from "../../core/http/respond";
import { handle } from "../../core/http/route";
import { alive } from "../sessions/service";
import { SESSION_COLUMNS, sessionJson } from "../sessions/routes";
import { USER_COLUMNS, userFromRow, userJson } from "../users/repository";

export function adminRoutes(c: Container) {
  return new Elysia({ prefix: "/api/v1/admin" })
    .get(
      "/users",
      handle(async ({ request, query }) => {
        await c.auth.admin(request);
        const { limit, offset } = paging(query);
        const pattern = likePattern(query.q ?? "");
        const db = c.dbs.reader();
        const where = "WHERE email @ILIKE($1) OR full_name @ILIKE($1)";
        const total = await db.one(`SELECT count(*) AS n FROM users ${where}`, [pattern]);
        const rows = await db.all(
          `SELECT ${USER_COLUMNS}, @TS(last_login_at) AS last_login_at,
                  (SELECT count(*) FROM sessions s WHERE s.user_id = users.id AND ${alive("s.")}) AS session_count
           FROM users ${where} ORDER BY users.created_at DESC, users.id DESC LIMIT $2 OFFSET $3`,
          [pattern, limit, offset],
        );
        const results = rows.map((r) => {
          const user = userFromRow(r);
          return { ...userJson(user), is_active: user.isActive, last_login_at: text(r.last_login_at), session_count: num(r.session_count) };
        });
        return json({ count: num(total!.n), limit, offset, results });
      }),
    )
    .delete(
      "/users/:id/sessions",
      handle(async ({ request, params }) => {
        await c.auth.admin(request);
        const id = parseId(params.id);
        const db = c.dbs.primary;
        if (!(await db.one("SELECT 1 AS ok FROM users WHERE id = $1", [id]))) throw ApiError.notFound();
        return json({ deleted: await db.run("DELETE FROM sessions WHERE user_id = $1", [id]) });
      }),
    )
    .get(
      "/sessions",
      handle(async ({ request, query }) => {
        await c.auth.admin(request);
        const { limit, offset } = paging(query);
        let userId = 0;
        if (query.user_id !== undefined) {
          userId = /^\d{1,18}$/.test(query.user_id) ? Number(query.user_id) : 0;
          if (userId <= 0) throw new ApiError(400, "user_id must be a positive integer.");
        }
        const db = c.dbs.reader();
        const where = `WHERE (@INT($1) = 0 OR s.user_id = @INT($1)) AND ${alive("s.")}`;
        const total = await db.one(`SELECT count(*) AS n FROM sessions s ${where}`, [userId]);
        const rows = await db.all(
          `SELECT ${SESSION_COLUMNS}, u.id AS user_id, u.email FROM sessions s JOIN users u ON u.id = s.user_id
           ${where} ORDER BY s.last_used_at DESC, s.id DESC LIMIT $2 OFFSET $3`,
          [userId, limit, offset],
        );
        const results = rows.map((r) => ({ ...sessionJson(r), user: { id: num(r.user_id), email: String(r.email) } }));
        return json({ count: num(total!.n), limit, offset, results });
      }),
    )
    .delete(
      "/sessions/:id",
      handle(async ({ request, params }) => {
        await c.auth.admin(request);
        const deleted = await c.dbs.primary.run("DELETE FROM sessions WHERE id = $1", [parseId(params.id)]);
        if (deleted === 0) throw ApiError.notFound();
        return noContent();
      }),
    );
}
