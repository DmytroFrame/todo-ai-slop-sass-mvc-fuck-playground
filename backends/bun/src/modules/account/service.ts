// Profile, password, plan, personal API tokens and account deletion.

import type { Container } from "../../container";
import { num, text, type Executor, type Row } from "../../core/db";
import { ApiError } from "../../core/errors";
import { planOf } from "../../core/plans";
import { randomToken, sha256Hex } from "../../core/security/tokens";
import * as validate from "../../core/validation";
import { alive } from "../sessions/service";
import { USER_COLUMNS, userFromRow, userJson, type User } from "../users/repository";

const TOKEN_COLUMNS = "id, name, key_prefix, @TS(created_at) AS created_at, @TS(last_used_at) AS last_used_at";

const tokenJson = (r: Row) => ({
  id: num(r.id),
  name: String(r.name),
  prefix: String(r.key_prefix),
  created_at: String(r.created_at),
  last_used_at: text(r.last_used_at),
});

export class AccountService {
  constructor(private readonly c: Container) {}

  /** The Me object: the user, the plan and usage counts. */
  async me(db: Executor, user: User) {
    const row = await db.one(
      `SELECT (SELECT count(*) FROM todos WHERE owner_id = $1) AS todos,
              (SELECT count(*) FROM api_tokens WHERE user_id = $1) AS api_tokens,
              (SELECT count(*) FROM sessions WHERE user_id = $1 AND ${alive()}) AS sessions`,
      [user.id],
    );
    return {
      ...userJson(user),
      subscription: planOf(user.plan),
      usage: { todos: num(row!.todos), api_tokens: num(row!.api_tokens), sessions: num(row!.sessions) },
    };
  }

  async rename(user: User, fullName: string) {
    if (validate.length(fullName) > 150) throw ApiError.field("full_name", "Ensure this field has at most 150 characters.");
    const row = await this.c.dbs.primary.one(`UPDATE users SET full_name = $2 WHERE id = $1 RETURNING ${USER_COLUMNS}`, [
      user.id,
      fullName,
    ]);
    return userFromRow(row!);
  }

  private async checkPassword(user: User, password: string) {
    const hash = await this.c.users.passwordHash(this.c.dbs.primary, user.id);
    return hash !== null && (await this.c.passwords.verify(password, hash)).valid;
  }

  /** The current session stays signed in; the others end only when asked. */
  async changePassword(user: User, sessionId: number, current: string, next: string, signOutOthers: boolean) {
    if (!(await this.checkPassword(user, current))) throw ApiError.field("current_password", "Incorrect password.");
    const problem = validate.password(next, user.email);
    if (problem) throw ApiError.field("new_password", problem);
    const hash = await this.c.passwords.hash(next);
    return this.c.dbs.primary.transaction(async (tx) => {
      await tx.run("UPDATE users SET password_hash = $2 WHERE id = $1", [user.id, hash]);
      return signOutOthers ? tx.run("DELETE FROM sessions WHERE user_id = $1 AND id <> $2", [user.id, sessionId]) : 0;
    });
  }

  async deleteAccount(user: User, password: string) {
    if (!(await this.checkPassword(user, password))) throw ApiError.field("password", "Incorrect password.");
    await this.c.dbs.primary.run("DELETE FROM users WHERE id = $1", [user.id]);
  }

  /** Manual switch until a payment provider is wired in. */
  async setPlan(user: User, code: string) {
    const row = await this.c.dbs.primary.one(`UPDATE users SET plan = $2 WHERE id = $1 RETURNING ${USER_COLUMNS}`, [
      user.id,
      code,
    ]);
    return userFromRow(row!);
  }

  async tokens(user: User) {
    const rows = await this.c.dbs
      .reader(user.id)
      .all(`SELECT ${TOKEN_COLUMNS} FROM api_tokens WHERE user_id = $1 ORDER BY created_at DESC, id DESC`, [user.id]);
    return rows.map(tokenJson);
  }

  /** The raw key is returned once and stored only as a hash. */
  async createToken(user: User, rawName: string) {
    const name = rawName.trim();
    if (!name || validate.length(name) > 100) throw ApiError.field("name", "Name must be 1-100 characters.");
    const plan = planOf(user.plan);
    return this.c.dbs.primary.transaction(async (tx) => {
      // Lock the user row so concurrent requests can't exceed the plan limit.
      await tx.one("SELECT 1 AS ok FROM users WHERE id = $1 @FOR_UPDATE", [user.id]);
      const count = await tx.one("SELECT count(*) AS n FROM api_tokens WHERE user_id = $1", [user.id]);
      if (num(count!.n) >= plan.max_api_tokens) {
        throw new ApiError(
          403,
          `Your ${plan.name} plan allows up to ${plan.max_api_tokens} API token(s). Upgrade for more.`,
          "plan_limit_reached",
        );
      }
      const key = randomToken("tk_");
      const row = await tx.one(
        `INSERT INTO api_tokens (user_id, name, key_hash, key_prefix) VALUES ($1, $2, $3, $4) RETURNING ${TOKEN_COLUMNS}`,
        [user.id, name, sha256Hex(key), key.slice(0, 10)],
      );
      return { ...tokenJson(row!), key };
    });
  }

  async deleteToken(user: User, id: number) {
    const deleted = await this.c.dbs.primary.run("DELETE FROM api_tokens WHERE id = $1 AND user_id = $2", [id, user.id]);
    if (deleted !== 1) throw ApiError.notFound();
  }
}
