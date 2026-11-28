// Authentication (spec/README.md §1). A JWT is valid only while its session exists;
// personal API tokens (tk_…) work on /todos only. During GET/HEAD the lookup runs on
// a replica and a miss is checked again on the primary.

import type { Config } from "../../config";
import { bool, num, type Databases, type Executor } from "../../core/db";
import { ApiError } from "../../core/errors";
import { current } from "../../core/http/context";
import { verifyAccessToken } from "../../core/security/jwt";
import { sha256Hex } from "../../core/security/tokens";
import { alive } from "../sessions/service";
import type { User, UserRepository } from "../users/repository";

export interface SessionAuth {
  user: User;
  sessionId: number;
}

export class Authenticator {
  constructor(
    private readonly dbs: Databases,
    private readonly users: UserRepository,
    private readonly config: Config,
  ) {}

  /** Account, session and admin endpoints: a JWT whose session is alive. */
  async session(request: Request): Promise<SessionAuth> {
    const token = bearer(request);
    const found = token && !token.startsWith("tk_") ? await this.lookup((db) => this.fromJwt(db, token)) : null;
    if (!found?.user.isActive) throw ApiError.unauthorized();
    this.noteRequest(found.user);
    return found;
  }

  async admin(request: Request): Promise<SessionAuth> {
    const auth = await this.session(request);
    if (!auth.user.isAdmin) throw new ApiError(403, "Administrator access required.", "admin_required");
    return auth;
  }

  /** Todo endpoints: a JWT or a personal API token, and a confirmed email. */
  async verified(request: Request): Promise<User> {
    const token = bearer(request);
    let user: User | null = null;
    if (token?.startsWith("tk_")) user = await this.lookup((db) => this.fromApiToken(db, token));
    else if (token) user = (await this.lookup((db) => this.fromJwt(db, token)))?.user ?? null;
    if (!user?.isActive) throw ApiError.unauthorized();
    if (!user.emailVerified) throw new ApiError(403, "Confirm your email address first.", "email_not_verified");
    this.noteRequest(user);
    return user;
  }

  private async lookup<T>(find: (db: Executor) => Promise<T | null>): Promise<T | null> {
    const db = this.dbs.reader();
    const found = await find(db);
    if (found || db === this.dbs.primary) return found;
    return find(this.dbs.primary);
  }

  private async fromJwt(db: Executor, token: string): Promise<SessionAuth | null> {
    const claims = verifyAccessToken(token, this.config.jwtSecret, Math.floor(Date.now() / 1000));
    if (!claims) return null;
    const live = await db.one(`SELECT 1 AS ok FROM sessions WHERE id = $1 AND user_id = $2 AND ${alive()}`, [
      claims.sessionId,
      claims.userId,
    ]);
    if (!live) return null;
    const user = await this.users.load(db, claims.userId);
    return user ? { user, sessionId: claims.sessionId } : null;
  }

  private async fromApiToken(db: Executor, token: string): Promise<User | null> {
    const hash = sha256Hex(token);
    const row = await db.one(
      "SELECT user_id, (last_used_at IS NULL OR last_used_at < @AGO('60 seconds')) AS stale FROM api_tokens WHERE key_hash = $1",
      [hash],
    );
    if (!row) return null;
    // last_used_at is kept to the minute: one write per token per minute, not per request.
    if (bool(row.stale)) await this.dbs.primary.run("UPDATE api_tokens SET last_used_at = @NOW WHERE key_hash = $1", [hash]);
    return this.users.load(db, num(row.user_id));
  }

  /** A writing request: this user's reads go to the primary for a moment. */
  private noteRequest(user: User) {
    if (!current()?.reading) this.dbs.noteWrite(user.id);
  }
}

function bearer(request: Request): string | null {
  const value = request.headers.get("authorization") ?? "";
  const space = value.indexOf(" ");
  if (space < 0 || value.slice(0, space).toLowerCase() !== "bearer") return null;
  const token = value.slice(space + 1).trim();
  return token || null;
}
