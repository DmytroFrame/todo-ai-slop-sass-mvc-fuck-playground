// Elysia on Bun.serve: the route table becomes Elysia routes; the rules of
// src/http/rules.ts run around them on Fetch Request/Response.
//
// Bun.serve (1.4.3, 1.4.4) answers nothing to HTTP/1.1 *pipelined* requests when the
// first one is handled asynchronously (README.md, Notes): run it behind a proxy.

import { Elysia } from "elysia";
import type { Container } from "../container";
import { ApiError } from "../core/errors";
import { runRequest } from "../core/http/context";
import type { Reply } from "../core/http/reply";
import { createCtx, parseQuery, type Route } from "../core/http/route";
import { DRAIN_LIMIT, HttpRules, measureHeaders, normalizePath } from "../http/rules";
import type { Server } from "../runtime/cli";

function toResponse(reply: Reply): Response {
  const headers = new Headers();
  for (const [name, value] of Object.entries(reply.headers)) {
    if (Array.isArray(value)) for (const v of value) headers.append(name, v);
    else headers.set(name, value);
  }
  return new Response(reply.body, { status: reply.status, headers });
}

interface ElysiaContext {
  request: Request;
  params?: Record<string, string>;
  body?: unknown;
}

type Register = (method: string, path: string, handler: (c: ElysiaContext) => Promise<Response>) => unknown;

export function buildElysia(routes: readonly Route[], rules: HttpRules, ip: WeakMap<Request, string>) {
  const app = new Elysia({ strictPath: true })
    // Bodies reach handlers as text; JsonBody applies the spec's rules (core/http/body.ts).
    .onParse(({ request }) => request.text())
    .onError(({ error, code }) => toResponse(code === "NOT_FOUND" ? ApiError.notFound().toReply() : rules.errorReply(error)));
  const register = app.route.bind(app) as unknown as Register;
  for (const route of routes) {
    register(route.method, route.path, async (c) => {
      const url = new URL(c.request.url);
      const ctx = createCtx({
        method: c.request.method,
        path: url.pathname,
        params: c.params ?? {},
        query: parseQuery(url.search),
        headers: c.request.headers,
        ip: ip.get(c.request) ?? "unknown",
        rawBody: () => (typeof c.body === "string" ? c.body : ""),
      });
      try {
        return toResponse(await route.handler(ctx));
      } catch (err) {
        return toResponse(rules.errorReply(err));
      }
    });
  }
  return app;
}

export type Fetch = (req: Request, peer: string | undefined) => Promise<Response>;

export function createFetch(c: Container, routes: readonly Route[]): Fetch {
  const rules = new HttpRules(routes, c.config, c.log);
  const ips = new WeakMap<Request, string>();
  const app = buildElysia(routes, rules, ips);

  async function route(req: Request, url: URL, ip: string): Promise<Response> {
    const { bytes, count } = measureHeaders(req.headers);
    const rejected = rules.screen({
      method: req.method,
      path: url.pathname,
      targetLength: url.pathname.length + url.search.length,
      headers: req.headers,
      headerBytes: bytes,
      headerCount: count,
    });
    if (rejected) {
      if (rejected.drain) await req.arrayBuffer().catch(() => undefined);
      return toResponse(rejected.reply);
    }
    // HEAD runs the GET handler; the server sends no body. Elysia gets a canonical URL:
    // it finds the path by position and misreads very short Host headers ("Host: x").
    const target = `http://localhost${url.pathname}${url.search}`;
    const forward = req.method === "HEAD" ? new Request(target, { method: "GET", headers: req.headers }) : new Request(target, req);
    ips.set(forward, ip);
    return app.handle(forward);
  }

  return async (req, peer) => {
    const started = performance.now();
    const url = new URL(req.url);
    url.pathname = normalizePath(url.pathname);
    const ip = rules.clientIp(req.headers, peer);
    const state = rules.state(req.method);

    const res = await runRequest(state, () =>
      route(req, url, ip).catch((err) => toResponse(rules.errorReply(err))),
    );
    const total = rules.decorate((k, v) => res.headers.set(k, v), req.headers.get("origin"), state, started);
    rules.logRequest(ip, req.method, url.pathname, res.status, total);
    return req.method === "HEAD" ? new Response(null, { status: res.status, headers: res.headers }) : res;
  };
}

/** Bun.serve with the Elysia app. */
export function listenElysia(c: Container, routes: readonly Route[], opts: { reusePort: boolean }): Server {
  const { config } = c;
  const fetch = createFetch(c, routes);
  const server = Bun.serve({
    hostname: config.host,
    port: config.port,
    maxRequestBodySize: config.maxBodyBytes + DRAIN_LIMIT, // rules.ts answers 413 above MAX_BODY_BYTES
    idleTimeout: config.idleTimeoutSecs,
    reusePort: opts.reusePort, // the kernel spreads connections over the processes
    fetch: (req, srv) => fetch(req, srv.requestIP(req)?.address),
  });
  return {
    address: `${server.hostname}:${server.port}`,
    stop: () => server.stop(),
    kill: () => void server.stop(true),
  };
}
