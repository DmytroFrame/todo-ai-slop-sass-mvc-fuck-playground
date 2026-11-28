// /api/v1/todos: a JWT or a personal API token, and a confirmed email.

import { Elysia } from "elysia";
import type { Container } from "../../container";
import { paging, parseId } from "../../core/http/params";
import { json, noContent } from "../../core/http/respond";
import { handle } from "../../core/http/route";
import { applyTodo, emptyTodo, inputFromRow, todoJson, WRITABLE } from "./model";
import { TodoService } from "./service";

export function todoRoutes(c: Container) {
  const todos = new TodoService(c);

  return new Elysia({ prefix: "/api/v1/todos" })
    .get(
      "",
      handle(async ({ request, query }) => {
        const user = await c.auth.verified(request);
        const { limit, offset } = paging(query);
        return json(await todos.list(user, { status: query.status, q: query.q, limit, offset }));
      }),
    )
    .post(
      "",
      handle(async ({ request, body }) => {
        const user = await c.auth.verified(request);
        body.allow(...WRITABLE);
        return json(await todos.create(user, applyTodo(emptyTodo(), body)), 201);
      }),
    )
    .post(
      "/clear-completed",
      handle(async ({ request }) => {
        const user = await c.auth.verified(request);
        return json({ deleted: await todos.clearCompleted(user) });
      }),
    )
    .get(
      "/:id",
      handle(async ({ request, params }) => {
        const user = await c.auth.verified(request);
        return json(todoJson(await todos.get(user, parseId(params.id))));
      }),
    )
    .patch(
      "/:id",
      handle(async ({ request, params, body }) => {
        const user = await c.auth.verified(request);
        const id = parseId(params.id);
        body.allow(...WRITABLE);
        const current = await todos.get(user, id, true);
        return json(await todos.update(user, id, applyTodo(inputFromRow(current), body)));
      }),
    )
    .delete(
      "/:id",
      handle(async ({ request, params }) => {
        const user = await c.auth.verified(request);
        await todos.delete(user, parseId(params.id));
        return noContent();
      }),
    );
}
