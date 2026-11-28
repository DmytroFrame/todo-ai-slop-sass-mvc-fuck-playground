// /api/v1/todos: a JWT or a personal API token, and a confirmed email.

import type { Container } from "../../container";
import { paging, parseId } from "../../core/http/params";
import { json, noContent } from "../../core/http/reply";
import { del, get, patch, post, type Route } from "../../core/http/route";
import { applyTodo, emptyTodo, inputFromRow, todoJson, WRITABLE } from "./model";
import { TodoService } from "./service";

export function todoRoutes(c: Container): Route[] {
  const todos = new TodoService(c);

  return [
    get("/api/v1/todos", async ({ headers, query }) => {
      const user = await c.auth.verified(headers);
      const { limit, offset } = paging(query);
      return json(await todos.list(user, { status: query.status, q: query.q, limit, offset }));
    }),
    post("/api/v1/todos", async ({ headers, body }) => {
      const user = await c.auth.verified(headers);
      body.allow(...WRITABLE);
      return json(await todos.create(user, applyTodo(emptyTodo(), body)), 201);
    }),
    post("/api/v1/todos/clear-completed", async ({ headers }) => {
      const user = await c.auth.verified(headers);
      return json({ deleted: await todos.clearCompleted(user) });
    }),
    get("/api/v1/todos/:id", async ({ headers, params }) => {
      const user = await c.auth.verified(headers);
      return json(todoJson(await todos.get(user, parseId(params.id))));
    }),
    patch("/api/v1/todos/:id", async ({ headers, params, body }) => {
      const user = await c.auth.verified(headers);
      const id = parseId(params.id);
      body.allow(...WRITABLE);
      const current = await todos.get(user, id, true);
      return json(await todos.update(user, id, applyTodo(inputFromRow(current), body)));
    }),
    del("/api/v1/todos/:id", async ({ headers, params }) => {
      const user = await c.auth.verified(headers);
      await todos.delete(user, parseId(params.id));
      return noContent();
    }),
  ];
}
