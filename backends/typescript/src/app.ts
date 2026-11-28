// The HTTP application: Elysia routes from every module, plus the cross-cutting
// rules of spec/README.md §6 (JSON errors, 404/405, CORS, security headers,
// Server-Timing, trailing slashes, HEAD, body limits) around them.

import { Elysia } from "elysia";
import type { Container } from "./container";
import { ApiError } from "./core/errors";
import { runRequest, type RequestState } from "./core/http/context";
import { noContent } from "./core/http/respond";
import { accountRoutes } from "./modules/account/routes";
import { adminRoutes } from "./modules/admin/routes";
import { authRoutes } from "./modules/auth/routes";
import { sessionRoutes } from "./modules/sessions/routes";
import { todoRoutes } from "./modules/todos/routes";

const MAX_HEADER_BYTES = 16 * 1024;
const MAX_HEADERS = 64;
/** A rejected body up to this size is read first, so the client gets our 413 instead of a reset. */
export const DRAIN_LIMIT = 8 * 1024 * 1024;

export function buildRoutes(c: Container) {
  return (
    new Elysia({ strictPath: true })
      // Bodies reach handlers as text; JsonBody applies the spec's rules (core/http/body.ts).
      .onParse(({ request }) => request.text())
      .onError(({ error, code }) => {
        if (error instanceof ApiError) return error.toResponse();
        if (code === "NOT_FOUND") return ApiError.notFound().toResponse();
        c.log.error({ err: error instanceof Error ? error.stack : String(error) }, "unhandled error");
        return ApiError.internal().toResponse();
      })
      .use(accountRoutes(c))
      .use(authRoutes(c))
      .use(sessionRoutes(c))
      .use(adminRoutes(c))
      .use(todoRoutes(c))
  );
}

/** Which methods each route path accepts, for 405 + Allow and bare OPTIONS. */
function methodTable(app: { routes: { method: string; path: string }[] }) {
  const byPath = new Map<string, { pattern: RegExp; methods: Set<string> }>();
  for (const route of app.routes) {
    let entry = byPath.get(route.path);
    if (!entry) {
      const source = route.path.replace(/[.*+?^${}()|[\]\\]/g, "\\$&").replace(/:[A-Za-z_]+/g, "[^/]+");
      byPath.set(route.path, (entry = { pattern: new RegExp(`^${source}$`), methods: new Set() }));
    }
    entry.methods.add(route.method);
    if (route.method === "GET") entry.methods.add("HEAD");
  }
  // Literal paths first, so /todos/clear-completed is not taken for /todos/:id.
  const table = [...byPath.entries()].sort(([a], [b]) => Number(a.includes(":")) - Number(b.includes(":")));
  return (path: string) => table.find(([, t]) => t.pattern.test(path))?.[1].methods ?? null;
}

export type Fetch = (req: Request, ip: string) => Promise<Response>;

export function createFetch(c: Container): Fetch {
  const app = buildRoutes(c);
  const allowed = methodTable(app);
  const { config, log } = c;

  const protocolError = (status: number, message: string) => {
    const res = new ApiError(status, message).toResponse();
    res.headers.set("Connection", "close");
    return res;
  };

  async function route(req: Request, url: URL): Promise<Response> {
    let size = req.method.length + url.pathname.length + url.search.length;
    let count = 0;
    req.headers.forEach((v, k) => {
      size += k.length + v.length + 4;
      count++;
    });
    if (size > MAX_HEADER_BYTES || count > MAX_HEADERS) return protocolError(431, "Request headers too large.");
    if (req.headers.has("transfer-encoding")) return protocolError(501, "Chunked request bodies are not supported.");
    const length = Number(req.headers.get("content-length") ?? 0);
    if (length > config.maxBodyBytes) {
      if (length <= config.maxBodyBytes + DRAIN_LIMIT) await req.arrayBuffer().catch(() => undefined);
      return protocolError(413, "Request body too large.");
    }

    const methods = allowed(url.pathname);
    const preflight = req.method === "OPTIONS" && req.headers.has("access-control-request-method");
    if (req.method === "OPTIONS" && methods) return noContent(); // CORS headers are added below
    if (preflight || !methods) return ApiError.notFound().toResponse();
    if (!methods.has(req.method)) {
      return new ApiError(405, "Method not allowed.").header("Allow", [...methods].join(", ")).toResponse();
    }
    // HEAD runs the GET handler; the server sends no body. Elysia gets a canonical URL:
    // it finds the path by position and misreads very short Host headers ("Host: x").
    const target = `http://localhost${url.pathname}${url.search}`;
    const forward = req.method === "HEAD" ? new Request(target, { method: "GET", headers: req.headers }) : new Request(target, req);
    return app.handle(forward);
  }

  return async (req, ip) => {
    const started = performance.now();
    const url = new URL(req.url);
    if (url.pathname.length > 1 && url.pathname.endsWith("/")) url.pathname = url.pathname.replace(/\/+$/, "");
    const state: RequestState = { ip, reading: req.method === "GET" || req.method === "HEAD", dbMs: 0, queries: 0, hashMs: 0 };

    const res = await runRequest(state, () =>
      route(req, url).catch((err) => {
        log.error({ err: err instanceof Error ? err.stack : String(err) }, "unhandled error");
        return ApiError.internal().toResponse();
      }),
    );

    const h = res.headers;
    h.set("X-Content-Type-Options", "nosniff");
    h.set("Cache-Control", "no-store");
    const origin = req.headers.get("origin");
    if (config.corsAllowOrigin && origin && (config.corsAllowOrigin === "*" || config.corsAllowOrigin === origin)) {
      h.set("Access-Control-Allow-Origin", config.corsAllowOrigin === "*" ? "*" : origin);
      h.set("Vary", "Origin");
      h.set("Access-Control-Allow-Headers", "Authorization, Content-Type");
      h.set("Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE, OPTIONS");
      h.set("Access-Control-Max-Age", "600");
    }
    const total = performance.now() - started;
    if (config.serverTiming) {
      const rest = Math.max(0, total - state.dbMs - state.hashMs);
      h.set(
        "Server-Timing",
        `db;dur=${state.dbMs.toFixed(3)};desc="${state.queries} queries", hash;dur=${state.hashMs.toFixed(3)}, ` +
          `app;dur=${rest.toFixed(3)}, total;dur=${total.toFixed(3)}`,
      );
    }
    log.info(`${ip} ${req.method} ${url.pathname} ${res.status} ${total.toFixed(1)}ms`);
    return req.method === "HEAD" ? new Response(null, { status: res.status, headers: h }) : res;
  };
}
