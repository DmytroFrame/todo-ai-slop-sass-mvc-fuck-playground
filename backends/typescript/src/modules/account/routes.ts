// /healthz, /api/v1/plans and /api/v1/me/* (JWT only: API tokens can't manage the account).

import type { Container } from "../../container";
import { ApiError } from "../../core/errors";
import { parseId } from "../../core/http/params";
import { json, noContent, withCookie } from "../../core/http/reply";
import { del, get, patch, post, put, type Route } from "../../core/http/route";
import { findPlan, PLANS } from "../../core/plans";
import { AccountService } from "./service";

export function accountRoutes(c: Container): Route[] {
  const account = new AccountService(c);

  return [
    get("/healthz", async () => {
      const ok = await c.dbs.primary.one("SELECT 1 AS ok").then(
        () => true,
        () => false,
      );
      return json({ status: ok ? "ok" : "degraded", database: ok ? "ok" : "unavailable" }, ok ? 200 : 503);
    }),
    get("/api/v1/plans", () => json({ plans: PLANS })),
    get("/api/v1/me", async ({ headers }) => {
      const { user } = await c.auth.session(headers);
      return json(await account.me(c.dbs.reader(user.id), user));
    }),
    patch("/api/v1/me", async ({ headers, body }) => {
      let { user } = await c.auth.session(headers);
      body.allow("full_name");
      const name = body.str("full_name");
      if (name !== undefined) user = await account.rename(user, name);
      return json(await account.me(c.dbs.primary, user));
    }),
    del("/api/v1/me", async ({ headers, body }) => {
      const { user } = await c.auth.session(headers);
      body.allow("password");
      await account.deleteAccount(user, body.requiredStr("password"));
      return withCookie(noContent(), c.sessions.cookie(null));
    }),
    post("/api/v1/me/password", async ({ headers, body }) => {
      const { user, sessionId } = await c.auth.session(headers);
      body.allow("current_password", "new_password", "sign_out_other_sessions");
      const current = body.requiredStr("current_password");
      const next = body.requiredStr("new_password");
      const signOut = body.get("sign_out_other_sessions") ?? null;
      if (signOut !== null && typeof signOut !== "boolean") {
        throw ApiError.field("sign_out_other_sessions", "Must be a boolean.");
      }
      const signedOut = await account.changePassword(user, sessionId, current, next, signOut === true);
      return json({ signed_out_sessions: signedOut });
    }),
    put("/api/v1/me/plan", async ({ headers, body }) => {
      const { user } = await c.auth.session(headers);
      body.allow("plan");
      const code = body.requiredStr("plan");
      if (!findPlan(code)) throw ApiError.field("plan", "Unknown plan.");
      return json(await account.me(c.dbs.primary, await account.setPlan(user, code)));
    }),
    get("/api/v1/me/tokens", async ({ headers }) => {
      const { user } = await c.auth.session(headers);
      return json({ results: await account.tokens(user) });
    }),
    post("/api/v1/me/tokens", async ({ headers, body }) => {
      const { user } = await c.auth.session(headers);
      body.allow("name");
      return json(await account.createToken(user, body.requiredStr("name")), 201);
    }),
    del("/api/v1/me/tokens/:id", async ({ headers, params }) => {
      const { user } = await c.auth.session(headers);
      await account.deleteToken(user, parseId(params.id));
      return noContent();
    }),
  ];
}
