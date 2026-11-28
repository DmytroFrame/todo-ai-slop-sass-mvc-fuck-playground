// The framework-neutral HTTP layer: route table, rules, replies, and both adapters
// driven through their frameworks with a small route table.

import { describe, expect, test } from "bun:test";
import type { AddressInfo } from "node:net";
import { createFetch } from "../src/adapters/elysia";
import { createExpressApp } from "../src/adapters/express";
import { loadConfig } from "../src/config";
import type { Container } from "../src/container";
import { ApiError } from "../src/core/errors";
import { current } from "../src/core/http/context";
import { json, noContent, withCookie } from "../src/core/http/reply";
import { createCtx, del, get, parseQuery, post, type Route } from "../src/core/http/route";
import { createLogger } from "../src/core/log";
import { HttpRules, MethodTable, normalizePath } from "../src/http/rules";

const config = loadConfig({ DEBUG: "1", CORS_ALLOW_ORIGIN: "https://app.example", SERVER_TIMING: "1" });
const log = createLogger("silent");
const c = { config, log } as unknown as Container;

const routes: Route[] = [
  get("/api/v1/todos", ({ query }) => json({ q: query.q ?? null, reading: current()?.reading })),
  post("/api/v1/todos", ({ body }) => json({ title: body.allow("title").requiredStr("title") }, 201)),
  post("/api/v1/todos/clear-completed", () => json({ cleared: true })),
  get("/api/v1/todos/:id", ({ params }) => json({ id: params.id })),
  del("/api/v1/todos/:id", () => withCookie(withCookie(noContent(), "a=1"), "b=2")),
  get("/boom", () => {
    throw new Error("boom");
  }),
  get("/teapot", () => {
    throw new ApiError(418, "Short and stout.").header("Retry-After", "5");
  }),
];

describe("route table and rules", () => {
  test("method table: Allow, HEAD with GET, literal paths first", () => {
    const table = new MethodTable(routes);
    expect([...table.allowed("/api/v1/todos")!].sort()).toEqual(["GET", "HEAD", "POST"]);
    expect([...table.allowed("/api/v1/todos/7")!].sort()).toEqual(["DELETE", "GET", "HEAD"]);
    expect([...table.allowed("/api/v1/todos/clear-completed")!]).toEqual(["POST"]);
    expect(table.allowed("/api/v1/todos/7/x")).toBeNull();
    expect(table.allowed("/nope")).toBeNull();
  });

  test("screen: protocol limits, OPTIONS, 404, 405", () => {
    const rules = new HttpRules(routes, config, log);
    const headers = (h: Record<string, string>) => ({ get: (k: string) => h[k] ?? null });
    const req = (method: string, path: string, h: Record<string, string> = {}, headerBytes = 10, headerCount = 1) =>
      rules.screen({ method, path, targetLength: path.length, headers: headers(h), headerBytes, headerCount });

    expect(req("GET", "/api/v1/todos")).toBeNull();
    expect(req("HEAD", "/api/v1/todos/1")).toBeNull();
    expect(req("GET", "/api/v1/todos", {}, 17 * 1024)!.reply.status).toBe(431);
    expect(req("GET", "/api/v1/todos", {}, 100, 65)!.reply.status).toBe(431);
    const chunked = req("POST", "/api/v1/todos", { "transfer-encoding": "chunked" })!;
    expect([chunked.reply.status, chunked.reply.headers.Connection]).toEqual([501, "close"]);
    const small = req("POST", "/api/v1/todos", { "content-length": String(config.maxBodyBytes + 1) })!;
    expect([small.reply.status, small.drain]).toEqual([413, true]);
    expect(req("POST", "/api/v1/todos", { "content-length": "999999999" })!.drain).toBe(false);
    expect(req("OPTIONS", "/api/v1/todos")!.reply.status).toBe(204);
    expect(req("OPTIONS", "/api/v1/todos", { "access-control-request-method": "GET" })!.reply.status).toBe(204);
    expect(req("OPTIONS", "/nope", { "access-control-request-method": "GET" })!.reply.status).toBe(404);
    expect(req("GET", "/nope")!.reply.status).toBe(404);
    const put = req("PUT", "/api/v1/todos")!.reply;
    expect([put.status, put.headers.Allow]).toEqual([405, "GET, HEAD, POST"]);
  });

  test("paths, queries, client address", () => {
    expect(normalizePath("/api/v1/plans/")).toBe("/api/v1/plans");
    expect(normalizePath("/api/v1/plans//")).toBe("/api/v1/plans");
    expect(normalizePath("/")).toBe("/");
    expect(parseQuery("?q=a%20b&q=c&limit=5")).toEqual({ q: "a b", limit: "5" });
    expect(parseQuery(null)).toEqual({});
    const odd = parseQuery("__proto__=x&constructor=y");
    expect([Object.keys(odd), odd["__proto__"], odd.constructor]).toEqual([["__proto__", "constructor"], "x", "y"]);
    const h = { get: (k: string) => (k === "x-forwarded-for" ? "203.0.113.9, 10.0.0.1" : null) };
    expect(new HttpRules(routes, config, log).clientIp(h, "127.0.0.1")).toBe("127.0.0.1");
    const trusting = new HttpRules(routes, { ...config, trustProxy: true }, log);
    expect(trusting.clientIp(h, "127.0.0.1")).toBe("203.0.113.9");
  });

  test("ctx parses the body once, lazily; errors become replies", () => {
    let reads = 0;
    const ctx = createCtx({
      method: "POST",
      path: "/x",
      params: {},
      query: {},
      headers: { get: (k) => (k === "content-type" ? "application/json" : null) },
      ip: "1.2.3.4",
      rawBody: () => (reads++, '{"title":"t"}'),
    });
    expect(reads).toBe(0);
    expect(ctx.body.str("title")).toBe("t");
    expect(ctx.body.has("title")).toBe(true);
    expect(reads).toBe(1);
    expect(ctx.client).toEqual({ ip: "1.2.3.4", userAgent: "" });

    const reply = new ApiError(401, "No.").header("Set-Cookie", "a=").header("Set-Cookie", "b=").toReply();
    expect(reply).toEqual({
      status: 401,
      headers: { "Set-Cookie": ["a=", "b="], "Content-Type": "application/json" },
      body: '{"error":"No."}',
    });
  });
});

/** The same requests against both adapters. */
const adapters: [string, () => Promise<{ base: string; close: () => void }>][] = [
  [
    "elysia",
    async () => {
      const fetch = createFetch(c, routes);
      const server = Bun.serve({ port: 0, hostname: "127.0.0.1", fetch: (req, srv) => fetch(req, srv.requestIP(req)?.address) });
      return { base: `http://127.0.0.1:${server.port}`, close: () => void server.stop(true) };
    },
  ],
  [
    "express",
    async () => {
      const server = createExpressApp(c, routes).listen(0, "127.0.0.1");
      await new Promise((r) => server.once("listening", r));
      const { port } = server.address() as AddressInfo;
      return { base: `http://127.0.0.1:${port}`, close: () => server.close() };
    },
  ],
];

for (const [name, start] of adapters) {
  describe(`${name} adapter`, () => {
    test("routes, bodies, errors and common headers", async () => {
      const { base, close } = await start();
      try {
        let r = await fetch(`${base}/api/v1/todos/?q=hi`, { headers: { Origin: "https://app.example" } });
        expect([r.status, await r.json()]).toEqual([200, { q: "hi", reading: true }]);
        expect(r.headers.get("x-content-type-options")).toBe("nosniff");
        expect(r.headers.get("cache-control")).toBe("no-store");
        expect(r.headers.get("access-control-allow-origin")).toBe("https://app.example");
        expect(r.headers.get("server-timing")).toContain("total;dur=");

        r = await fetch(`${base}/api/v1/todos`, { method: "POST", headers: { "Content-Type": "application/json" }, body: '{"title":"x"}' });
        expect([r.status, await r.json()]).toEqual([201, { title: "x" }]);
        r = await fetch(`${base}/api/v1/todos`, { method: "POST", headers: { "Content-Type": "text/plain" }, body: "x" });
        expect(r.status).toBe(415);
        r = await fetch(`${base}/api/v1/todos`, { method: "POST", headers: { "Content-Type": "application/json" }, body: '{"nope":1}' });
        expect([r.status, (await r.json()).fields]).toEqual([400, ["nope"]]);

        r = await fetch(`${base}/api/v1/todos/clear-completed`, { method: "POST" });
        expect(await r.json()).toEqual({ cleared: true });
        r = await fetch(`${base}/api/v1/todos/42`);
        expect(await r.json()).toEqual({ id: "42" });
        r = await fetch(`${base}/api/v1/todos/42`, { method: "DELETE" });
        expect([r.status, r.headers.getSetCookie()]).toEqual([204, ["a=1", "b=2"]]);

        r = await fetch(`${base}/api/v1/todos`, { method: "PUT" });
        expect([r.status, r.headers.get("allow")]).toEqual([405, "GET, HEAD, POST"]);
        r = await fetch(`${base}/nope`);
        expect([r.status, await r.json()]).toEqual([404, { error: "Not found." }]);
        r = await fetch(`${base}/boom`);
        expect([r.status, await r.json()]).toEqual([500, { error: "Internal server error." }]);
        r = await fetch(`${base}/teapot`);
        expect([r.status, r.headers.get("retry-after")]).toEqual([418, "5"]);
        r = await fetch(`${base}/api/v1/todos/1`, { method: "HEAD" });
        expect([r.status, await r.text()]).toEqual([200, ""]);
      } finally {
        close();
      }
    });
  });
}
