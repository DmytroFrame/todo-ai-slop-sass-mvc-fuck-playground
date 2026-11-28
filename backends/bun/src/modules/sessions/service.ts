// Sessions (spec/README.md §1): one row per signed-in device. The refresh token
// travels only in an httpOnly SameSite=Strict cookie scoped to the refresh endpoint.

import type { Config } from "../../config";
import type { Executor } from "../../core/db";
import { num } from "../../core/db";
import { signAccessToken } from "../../core/security/jwt";
import { randomToken, sha256Hex } from "../../core/security/tokens";
import { userJson, type User } from "../users/repository";

export const COOKIE_NAME = "taskly_refresh";
const COOKIE_PATH = "/api/v1/auth/refresh";
const COOKIE_MAX_AGE = 365 * 24 * 3600;

/** SQL condition "session still alive" for a column prefix ("" or "s."). */
export const alive = (prefix = "") => `${prefix}last_used_at > @AGO('365 days')`;

export interface Client {
  ip: string;
  userAgent: string;
}

export class SessionService {
  constructor(private readonly config: Config) {}

  /** Set-Cookie for the refresh token; null expires it. */
  cookie(token: string | null): string {
    const secure = this.config.cookieSecure ? "; Secure" : "";
    return `${COOKIE_NAME}=${token ?? ""}; Path=${COOKIE_PATH}; Max-Age=${token ? COOKIE_MAX_AGE : 0}; HttpOnly; SameSite=Strict${secure}`;
  }

  /** The refresh token from the request's Cookie header. */
  cookieValue(header: string | null): string | null {
    for (const pair of (header ?? "").split(";")) {
      const eq = pair.indexOf("=");
      if (eq > 0 && pair.slice(0, eq).trim() === COOKIE_NAME) {
        const value = pair.slice(eq + 1).trim();
        if (value) return value;
      }
    }
    return null;
  }

  accessJson(userId: number, sessionId: number) {
    const ttl = this.config.accessTokenTtl;
    const now = Math.floor(Date.now() / 1000);
    return {
      access_token: signAccessToken(userId, sessionId, now, ttl, this.config.jwtSecret),
      token_type: "Bearer",
      expires_in: ttl,
      session_id: sessionId,
    };
  }

  purgeExpired(db: Executor, userId: number) {
    return db.run(`DELETE FROM sessions WHERE user_id = $1 AND NOT (${alive()})`, [userId]);
  }

  /** Login/signup: a new session. Returns the response body and the refresh token. */
  async start(db: Executor, user: User, client: Client) {
    await this.purgeExpired(db, user.id);
    const refresh = randomToken("rt_");
    const row = await db.one(
      "INSERT INTO sessions (user_id, refresh_token_hash, user_agent, ip) VALUES ($1, $2, $3, $4) RETURNING id",
      [user.id, sha256Hex(refresh), [...client.userAgent].slice(0, 255).join(""), client.ip],
    );
    return { body: { ...this.accessJson(user.id, num(row!.id)), user: userJson(user) }, refresh };
  }
}
