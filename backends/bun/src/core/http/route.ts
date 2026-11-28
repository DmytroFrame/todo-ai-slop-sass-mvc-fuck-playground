// The context a module's handler receives, built from Elysia's. The body is parsed
// only when a handler asks for it, like the other backends.

import { current } from "./context";
import { JsonBody } from "./body";
import type { Client } from "../../modules/sessions/service";

export interface Ctx {
  request: Request;
  params: Record<string, string>;
  query: Record<string, string | undefined>;
  readonly body: JsonBody;
  readonly client: Client;
}

export type Handler = (ctx: Ctx) => Promise<Response> | Response;

interface ElysiaContext {
  request: Request;
  params?: Record<string, string>;
  query?: Record<string, string | undefined>;
  body?: unknown;
}

export function handle(fn: Handler) {
  return (c: ElysiaContext) => {
    let body: JsonBody | undefined;
    const ctx: Ctx = {
      request: c.request,
      params: c.params ?? {},
      query: c.query ?? {},
      get body() {
        return (body ??= JsonBody.parse(typeof c.body === "string" ? c.body : "", c.request.headers.get("content-type")));
      },
      get client() {
        return { ip: current()?.ip ?? "unknown", userAgent: c.request.headers.get("user-agent") ?? "" };
      },
    };
    return fn(ctx);
  };
}
