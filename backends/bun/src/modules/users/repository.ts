// Users: columns, row mapping and lookups shared by the modules.

import { bool, num, type Executor, type Row } from "../../core/db";

export const USER_COLUMNS =
  "id, email, full_name, email_verified, plan, is_admin, is_active, @TS(created_at) AS created_at";

export interface User {
  id: number;
  email: string;
  fullName: string;
  emailVerified: boolean;
  plan: string;
  isAdmin: boolean;
  isActive: boolean;
  createdAt: string;
}

export function userFromRow(r: Row): User {
  return {
    id: num(r.id),
    email: String(r.email),
    fullName: String(r.full_name),
    emailVerified: bool(r.email_verified),
    plan: String(r.plan),
    isAdmin: bool(r.is_admin),
    isActive: bool(r.is_active),
    createdAt: String(r.created_at),
  };
}

/** The public User object (spec/api/openapi.yaml, User). */
export function userJson(u: User) {
  return {
    id: u.id,
    email: u.email,
    full_name: u.fullName,
    email_verified: u.emailVerified,
    plan: u.plan,
    is_admin: u.isAdmin,
    created_at: u.createdAt,
  };
}

export class UserRepository {
  async load(db: Executor, id: number): Promise<User | null> {
    const row = await db.one(`SELECT ${USER_COLUMNS} FROM users WHERE id = $1`, [id]);
    return row ? userFromRow(row) : null;
  }

  async passwordHash(db: Executor, id: number): Promise<string | null> {
    const row = await db.one<{ password_hash: string }>("SELECT password_hash FROM users WHERE id = $1", [id]);
    return row?.password_hash ?? null;
  }
}
