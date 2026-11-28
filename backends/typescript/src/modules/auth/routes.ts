// /api/v1/auth/*

import { Elysia } from "elysia";
import type { Container } from "../../container";
import { ApiError } from "../../core/errors";
import { json, noContent, withCookie } from "../../core/http/respond";
import { handle, type Ctx, type Handler } from "../../core/http/route";
import { AuthService } from "./service";

export function authRoutes(c: Container) {
  const auth = new AuthService(c);

  /** Per-IP rate limit for the unauthenticated auth endpoints (spec/README.md §5). */
  const limited = (fn: Handler) =>
    handle((ctx: Ctx) => {
      const wait = c.limiter.check(`auth|${ctx.client.ip}`, c.config.authRateLimit, Math.floor(Date.now() / 1000));
      if (wait !== null) throw new ApiError(429, "Too many requests, slow down.").header("Retry-After", String(wait));
      return fn(ctx);
    });
  const rejected = () =>
    new ApiError(401, "Invalid or expired session.").header("Set-Cookie", c.sessions.cookie(null)); // drop a dead cookie

  return new Elysia({ prefix: "/api/v1/auth" })
    .post(
      "/signup",
      limited(async ({ body, client }) => {
        body.allow("email", "password", "full_name");
        const input = { email: body.requiredStr("email"), password: body.requiredStr("password"), fullName: body.str("full_name") ?? "" };
        const { body: session, refresh } = await auth.signup(input, client);
        return withCookie(json(session, 201), c.sessions.cookie(refresh));
      }),
    )
    .post(
      "/login",
      limited(async ({ body, client }) => {
        body.allow("email", "password");
        const { body: session, refresh } = await auth.login(
          { email: body.requiredStr("email"), password: body.requiredStr("password") },
          client,
        );
        return withCookie(json(session), c.sessions.cookie(refresh));
      }),
    )
    .post(
      "/refresh",
      limited(async ({ request, body, client }) => {
        if (!request.headers.get("x-requested-with")) {
          throw new ApiError(403, "Missing X-Requested-With header.", "csrf_check_failed");
        }
        body.allow();
        const token = c.sessions.cookieValue(request.headers.get("cookie"));
        const rotated = token ? await auth.refresh(token, client) : null;
        if (!rotated) throw rejected();
        return withCookie(json(rotated.body), c.sessions.cookie(rotated.refresh));
      }),
    )
    .post(
      "/verify-email",
      limited(async ({ body }) => {
        body.allow("token");
        return json(await auth.verifyEmail(body.requiredStr("token")));
      }),
    )
    .post(
      "/resend-verification",
      handle(async ({ request }) => {
        const { user } = await c.auth.session(request);
        await auth.resendVerification(user);
        return json({ detail: "Verification email sent." }, 202);
      }),
    )
    .post(
      "/password-reset",
      limited(async ({ body }) => {
        body.allow("email");
        await auth.requestPasswordReset(body.requiredStr("email"));
        return json({ detail: "If an account exists for that email, a reset link is on its way." }, 202);
      }),
    )
    .post(
      "/password-reset/confirm",
      limited(async ({ body }) => {
        body.allow("token", "new_password");
        await auth.confirmPasswordReset(body.requiredStr("token"), body.requiredStr("new_password"));
        return withCookie(noContent(), c.sessions.cookie(null));
      }),
    );
}
