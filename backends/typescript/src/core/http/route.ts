// Framework-neutral routes: a module exports a table of { method, path, handler },
// a handler gets a Ctx and returns a Reply. The adapters (src/adapters) register the
// table with their framework and build the Ctx from their request.

import { JsonBody } from "./body";
import type { Reply } from "./reply";
import type { Client } from "../../modules/sessions/service";

export type Method = "GET" | "POST" | "PUT" | "PATCH" | "DELETE";

/** Request headers by (case-insensitive) name; Fetch `Headers` is one. */
export interface HeaderReader {
  get(name: string): string | null;
}

export interface Ctx {
  method: string;
  /** Normalized path (no trailing slash). */
  path: string;
  params: Record<string, string>;
  query: Record<string, string | undefined>;
  headers: HeaderReader;
  /** Parsed from the raw body text on first use (core/http/body.ts). */
  readonly body: JsonBody;
  readonly client: Client;
}

export type Handler = (ctx: Ctx) => Promise<Reply> | Reply;

export interface Route {
  method: Method;
  /** Express-style pattern: /api/v1/todos/:id */
  path: string;
  handler: Handler;
}

export const get = (path: string, handler: Handler): Route => ({ method: "GET", path, handler });
export const post = (path: string, handler: Handler): Route => ({ method: "POST", path, handler });
export const put = (path: string, handler: Handler): Route => ({ method: "PUT", path, handler });
export const patch = (path: string, handler: Handler): Route => ({ method: "PATCH", path, handler });
export const del = (path: string, handler: Handler): Route => ({ method: "DELETE", path, handler });

export interface CtxInit {
  method: string;
  path: string;
  params: Record<string, string>;
  query: Record<string, string | undefined>;
  headers: HeaderReader;
  ip: string;
  /** The raw body text ("" when there is none). */
  rawBody: () => string;
}

export function createCtx(init: CtxInit): Ctx {
  let body: JsonBody | undefined;
  let client: Client | undefined;
  return {
    method: init.method,
    path: init.path,
    params: init.params,
    query: init.query,
    headers: init.headers,
    get body() {
      return (body ??= JsonBody.parse(init.rawBody(), init.headers.get("content-type")));
    },
    get client() {
      return (client ??= { ip: init.ip, userAgent: init.headers.get("user-agent") ?? "" });
    },
  };
}

/** Query string → first value of each key (the same in every adapter). */
export function parseQuery(search: string | null | undefined): Record<string, string | undefined> {
  const out: Record<string, string | undefined> = Object.create(null);
  if (search?.startsWith("?")) search = search.slice(1);
  if (!search) return out;
  for (const [k, v] of new URLSearchParams(search)) if (out[k] === undefined) out[k] = v;
  return out;
}
