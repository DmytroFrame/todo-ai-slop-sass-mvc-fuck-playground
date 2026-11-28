// Signup, login, refresh, email verification and password reset.

import type { Container } from "../../container";
import { isUniqueViolation, num, type Executor } from "../../core/db";
import { ApiError } from "../../core/errors";
import { randomToken, sha256Hex } from "../../core/security/tokens";
import * as validate from "../../core/validation";
import { alive, type Client } from "../sessions/service";
import { USER_COLUMNS, userFromRow, userJson, type User } from "../users/repository";

const VERIFY = { purpose: "verify_email", ttl: 3 * 24 * 3600 };
const RESET = { purpose: "password_reset", ttl: 3600 };

const invalidLink = () => new ApiError(400, "This link is invalid or has expired.", "invalid_token");

export class AuthService {
  constructor(private readonly c: Container) {}

  async signup(input: { email: string; password: string; fullName: string }, client: Client) {
    const checked = validate.email(input.email);
    if ("error" in checked) throw ApiError.field("email", checked.error);
    const email = checked.ok;
    const problem = validate.password(input.password, email);
    if (problem) throw ApiError.field("password", problem);
    if (validate.length(input.fullName) > 150) {
      throw ApiError.field("full_name", "Ensure this field has at most 150 characters.");
    }

    const hash = await this.c.passwords.hash(input.password);
    const db = this.c.dbs.primary;
    let user: User;
    try {
      const row = await db.one(
        `INSERT INTO users (email, password_hash, full_name) VALUES ($1, $2, $3) RETURNING ${USER_COLUMNS}`,
        [email, hash, input.fullName],
      );
      user = userFromRow(row!);
    } catch (err) {
      if (isUniqueViolation(err)) throw ApiError.field("email", "An account with this email already exists.").withStatus(409);
      throw err;
    }
    await this.sendVerification(db, user);
    return this.c.sessions.start(db, user, client);
  }

  async login(input: { email: string; password: string }, client: Client) {
    const email = input.email.trim().toLowerCase();
    const db = this.c.dbs.primary;
    const row = await db.one<{ id: unknown; password_hash: string }>("SELECT id, password_hash FROM users WHERE email = $1", [email]);
    // Always hash, so the response time doesn't reveal whether the email exists.
    const check = await this.c.passwords.verify(input.password, row?.password_hash ?? null);
    const user = row && check.valid ? await this.c.users.load(db, num(row.id)) : null;
    if (!user?.isActive) throw new ApiError(401, "Invalid email or password.");

    if (check.needsRehash) {
      await db.run("UPDATE users SET password_hash = $2 WHERE id = $1", [user.id, await this.c.passwords.hash(input.password)]);
    }
    await db.run("UPDATE users SET last_login_at = @NOW WHERE id = $1", [user.id]);
    return this.c.sessions.start(db, user, client);
  }

  /**
   * Rotate the refresh token. One UPDATE, no transaction: the row is locked only while
   * it is updated. A concurrent refresh with the same token re-checks the condition
   * after this one commits, finds the token rotated away and is treated as a replay.
   * Returns null when the session can't be refreshed.
   */
  async refresh(token: string, client: Client) {
    const hash = sha256Hex(token);
    const fresh = randomToken("rt_");
    const db = this.c.dbs.primary;
    const row = await db.one(
      `UPDATE sessions SET previous_refresh_token_hash = refresh_token_hash, refresh_token_hash = $2,
         last_used_at = @NOW, user_agent = $3, ip = $4
       WHERE refresh_token_hash = $1 AND ${alive()}
         AND EXISTS (SELECT 1 FROM users u WHERE u.id = sessions.user_id AND u.is_active)
       RETURNING id, user_id`,
      [hash, sha256Hex(fresh), [...client.userAgent].slice(0, 255).join(""), client.ip],
    );
    if (row) return { body: this.c.sessions.accessJson(num(row.user_id), num(row.id)), refresh: fresh };

    // Not rotated: an expired session, an inactive user, or a previous (copied) token.
    const gone = await db.all(
      `DELETE FROM sessions WHERE refresh_token_hash = $1 OR previous_refresh_token_hash = $1
       RETURNING id, user_id, previous_refresh_token_hash = $1 AS replayed`,
      [hash],
    );
    for (const s of gone) {
      if (s.replayed === true || s.replayed === 1) {
        this.c.log.warn({ user: num(s.user_id), session: num(s.id) }, "refresh token replay: session ended");
      }
    }
    return null;
  }

  async verifyEmail(token: string) {
    const db = this.c.dbs.primary;
    const userId = await consume(db, token, VERIFY.purpose);
    if (userId === null) throw invalidLink();
    const row = await db.one(`UPDATE users SET email_verified = TRUE WHERE id = $1 RETURNING ${USER_COLUMNS}`, [userId]);
    return { user: userJson(userFromRow(row!)) };
  }

  async resendVerification(user: User) {
    if (user.emailVerified) throw new ApiError(400, "Your email is already confirmed.", "already_verified");
    const db = this.c.dbs.primary;
    const left = await cooldownLeft(db, user.id, VERIFY.purpose);
    if (left > 0) {
      throw new ApiError(429, "Please wait before requesting another email.").header("Retry-After", String(left));
    }
    await this.sendVerification(db, user);
  }

  /** Never reveals whether the account exists. */
  async requestPasswordReset(rawEmail: string) {
    const db = this.c.dbs.primary;
    const row = await db.one("SELECT id, email, is_active FROM users WHERE email = $1", [rawEmail.trim().toLowerCase()]);
    if (!row || !(row.is_active === true || row.is_active === 1)) return;
    const id = num(row.id);
    if ((await cooldownLeft(db, id, RESET.purpose)) > 0) return;
    const token = await createEmailToken(db, id, RESET);
    const site = this.c.mailer.siteName;
    this.c.mailer.send(
      String(row.email),
      `Reset your ${site} password`,
      `Hi,\r\n\r\nSomeone requested a password reset for your ${site} account.\r\n` +
        `To choose a new password, open this link (valid for 1 hour):\r\n\r\n` +
        `${this.c.config.appUrl}/reset-password?token=${token}\r\n\r\n` +
        `If it wasn't you, just ignore this email.\r\n\r\n— The ${site} team`,
    );
  }

  /** One transaction: an invalid new password rolls back the token, so the link can be retried. */
  async confirmPasswordReset(token: string, newPassword: string) {
    await this.c.dbs.primary.transaction(async (tx) => {
      const userId = await consume(tx, token, RESET.purpose);
      const user = userId === null ? null : await this.c.users.load(tx, userId);
      if (!user) throw invalidLink();
      const problem = validate.password(newPassword, user.email);
      if (problem) throw ApiError.field("new_password", problem);
      const hash = await this.c.passwords.hash(newPassword);
      // The link proves mailbox ownership, so the email counts as verified.
      await tx.run("UPDATE users SET password_hash = $2, email_verified = TRUE WHERE id = $1", [user.id, hash]);
      await tx.run("UPDATE email_tokens SET used_at = @NOW WHERE user_id = $1 AND purpose = $2 AND used_at IS NULL", [
        user.id,
        RESET.purpose,
      ]);
      // Whoever knew the old password may be signed in somewhere: end every session.
      await tx.run("DELETE FROM sessions WHERE user_id = $1", [user.id]);
    });
  }

  private async sendVerification(db: Executor, user: User) {
    const token = await createEmailToken(db, user.id, VERIFY);
    const site = this.c.mailer.siteName;
    this.c.mailer.send(
      user.email,
      `Confirm your email for ${site}`,
      `Hi,\r\n\r\nThanks for signing up for ${site}! Please confirm your email address:\r\n\r\n` +
        `${this.c.config.appUrl}/verify-email?token=${token}\r\n\r\n` +
        `If you didn't create an account, you can ignore this email.\r\n\r\n— The ${site} team`,
    );
  }
}

async function createEmailToken(db: Executor, userId: number, kind: { purpose: string; ttl: number }) {
  const raw = randomToken();
  await db.run(
    "INSERT INTO email_tokens (user_id, purpose, token_hash, expires_at) VALUES ($1, $2, $3, @IN_SECS($4))",
    [userId, kind.purpose, sha256Hex(raw), kind.ttl],
  );
  return raw;
}

/** Mark a one-time email token used; its user id if it was valid. */
async function consume(db: Executor, raw: string, purpose: string): Promise<number | null> {
  const row = await db.one(
    `UPDATE email_tokens SET used_at = @NOW
     WHERE token_hash = $1 AND purpose = $2 AND used_at IS NULL AND expires_at > @NOW
     RETURNING user_id`,
    [sha256Hex(raw), purpose],
  );
  return row ? num(row.user_id) : null;
}

/** Seconds until another email of this purpose may be sent (0 = now). */
async function cooldownLeft(db: Executor, userId: number, purpose: string): Promise<number> {
  const row = await db.one(
    "SELECT @SECS_UNTIL(@PLUS(MAX(created_at), '60 seconds')) AS wait FROM email_tokens WHERE user_id = $1 AND purpose = $2",
    [userId, purpose],
  );
  return Math.max(0, row?.wait == null ? 0 : num(row.wait));
}
