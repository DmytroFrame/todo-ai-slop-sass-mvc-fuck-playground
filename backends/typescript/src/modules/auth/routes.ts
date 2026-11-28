// /api/v1/auth/*

import type { Container } from "../../container";
import { ApiError } from "../../core/errors";
import { json, noContent, withCookie } from "../../core/http/reply";
import { post, type Ctx, type Handler, type Route } from "../../core/http/route";
import { AuthService } from "./service";

export function authRoutes(c: Container): Route[] {
  const auth = new AuthService(c);

  /** Per-IP rate limit for the unauthenticated auth endpoints (spec/README.md §5). */
  const limited =
    (fn: Handler): Handler =>
    (ctx: Ctx) => {
      const wait = c.limiter.check(`auth|${ctx.client.ip}`, c.config.authRateLimit, Math.floor(Date.now() / 1000));
      if (wait !== null) throw new ApiError(429, "Too many requests, slow down.").header("Retry-After", String(wait));
      return fn(ctx);
    };
  const rejected = () =>
    new ApiError(401, "Invalid or expired session.").header("Set-Cookie", c.sessions.cookie(null)); // drop a dead cookie

  return [
    post("/api/v1/auth/signup", limited(async ({ body, client }) => {
      body.allow("email", "password", "full_name");
      const input = { email: body.requiredStr("email"), password: body.requiredStr("password"), fullName: body.str("full_name") ?? "" };
      const { body: session, refresh } = await auth.signup(input, client);
      return withCookie(json(session, 201), c.sessions.cookie(refresh));
    })),
    post("/api/v1/auth/login", limited(async ({ body, client }) => {
      body.allow("email", "password");
      const { body: session, refresh } = await auth.login(
        { email: body.requiredStr("email"), password: body.requiredStr("password") },
        client,
      );
      return withCookie(json(session), c.sessions.cookie(refresh));
    })),
    post("/api/v1/auth/refresh", limited(async ({ headers, body, client }) => {
      if (!headers.get("x-requested-with")) {
        throw new ApiError(403, "Missing X-Requested-With header.", "csrf_check_failed");
      }
      body.allow();
      const token = c.sessions.cookieValue(headers.get("cookie"));
      const rotated = token ? await auth.refresh(token, client) : null;
      if (!rotated) throw rejected();
      return withCookie(json(rotated.body), c.sessions.cookie(rotated.refresh));
    })),
    post("/api/v1/auth/verify-email", limited(async ({ body }) => {
      body.allow("token");
      return json(await auth.verifyEmail(body.requiredStr("token")));
    })),
    post("/api/v1/auth/resend-verification", async ({ headers }) => {
      const { user } = await c.auth.session(headers);
      await auth.resendVerification(user);
      return json({ detail: "Verification email sent." }, 202);
    }),
    post("/api/v1/auth/password-reset", limited(async ({ body }) => {
      body.allow("email");
      await auth.requestPasswordReset(body.requiredStr("email"));
      return json({ detail: "If an account exists for that email, a reset link is on its way." }, 202);
    })),
    post("/api/v1/auth/password-reset/confirm", limited(async ({ body }) => {
      body.allow("token", "new_password");
      await auth.confirmPasswordReset(body.requiredStr("token"), body.requiredStr("new_password"));
      return withCookie(noContent(), c.sessions.cookie(null));
    })),
  ];
}
