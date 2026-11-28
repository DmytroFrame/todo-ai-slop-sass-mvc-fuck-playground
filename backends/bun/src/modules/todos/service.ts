// Todo CRUD.

import type { Container } from "../../container";
import { num } from "../../core/db";
import { ApiError } from "../../core/errors";
import { likePattern } from "../../core/http/params";
import { planOf } from "../../core/plans";
import type { User } from "../users/repository";
import { statusCondition, TODO_COLUMNS, TODO_ORDER, todoJson, type TodoInput } from "./model";

export class TodoService {
  constructor(private readonly c: Container) {}

  async list(user: User, opts: { status?: string; q?: string; limit: number; offset: number }) {
    const condition = statusCondition(opts.status);
    if (condition === null) {
      throw new ApiError(400, "Invalid status filter.").with("allowed", ["all", "active", "done", "overdue"]);
    }
    const db = this.c.dbs.reader(user.id);
    const pattern = likePattern(opts.q ?? "");
    const where = `WHERE owner_id = $1 AND (${condition}) AND (title @ILIKE($2) OR notes @ILIKE($2))`;
    const total = await db.one(`SELECT count(*) AS n FROM todos ${where}`, [user.id, pattern]);
    const rows = await db.all(`SELECT ${TODO_COLUMNS} FROM todos ${where} ${TODO_ORDER} LIMIT $3 OFFSET $4`, [
      user.id,
      pattern,
      opts.limit,
      opts.offset,
    ]);
    return { count: num(total!.n), limit: opts.limit, offset: opts.offset, results: rows.map(todoJson) };
  }

  async create(user: User, t: TodoInput) {
    const plan = planOf(user.plan);
    return this.c.dbs.primary.transaction(async (tx) => {
      // Lock the user row so concurrent creates can't exceed the plan limit.
      await tx.one("SELECT 1 AS ok FROM users WHERE id = $1 @FOR_UPDATE", [user.id]);
      if (plan.max_todos !== null) {
        const count = await tx.one("SELECT count(*) AS n FROM todos WHERE owner_id = $1", [user.id]);
        if (num(count!.n) >= plan.max_todos) {
          throw new ApiError(
            403,
            `Your ${plan.name} plan allows up to ${plan.max_todos} tasks. Upgrade to Pro or delete some tasks.`,
            "plan_limit_reached",
          );
        }
      }
      const row = await tx.one(
        `INSERT INTO todos (owner_id, title, notes, priority, due_date, is_done, completed_at)
         VALUES ($1, $2, $3, $4, @DATE($5), @BOOL($6), CASE WHEN @BOOL($6) THEN @NOW END) RETURNING ${TODO_COLUMNS}`,
        [user.id, t.title, t.notes, t.priority, t.dueDate, t.isDone],
      );
      return todoJson(row!);
    });
  }

  async get(user: User, id: number, fresh = false) {
    const db = fresh ? this.c.dbs.primary : this.c.dbs.reader(user.id);
    const row = await db.one(`SELECT ${TODO_COLUMNS} FROM todos WHERE id = $1 AND owner_id = $2`, [id, user.id]);
    if (!row) throw ApiError.notFound();
    return row;
  }

  async update(user: User, id: number, t: TodoInput) {
    const row = await this.c.dbs.primary.one(
      `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = @DATE($6),
         completed_at = CASE WHEN @BOOL($7) = is_done THEN completed_at WHEN @BOOL($7) THEN @NOW END,
         is_done = @BOOL($7), updated_at = @NOW
       WHERE id = $1 AND owner_id = $2 RETURNING ${TODO_COLUMNS}`,
      [id, user.id, t.title, t.notes, t.priority, t.dueDate, t.isDone],
    );
    if (!row) throw ApiError.notFound();
    return todoJson(row);
  }

  async delete(user: User, id: number) {
    if ((await this.c.dbs.primary.run("DELETE FROM todos WHERE id = $1 AND owner_id = $2", [id, user.id])) !== 1) {
      throw ApiError.notFound();
    }
  }

  clearCompleted(user: User) {
    return this.c.dbs.primary.run("DELETE FROM todos WHERE owner_id = $1 AND is_done", [user.id]);
  }
}
