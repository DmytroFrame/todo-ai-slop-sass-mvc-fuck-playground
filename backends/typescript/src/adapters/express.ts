// Express 5 on node:http (Node.js, or Bun's node:http): the route table becomes
// real Express routes (app.get/post/…), the rules of src/http/rules.ts run as
// middleware in front of them, errors go through an Express error handler. The raw
// body is read here (no body-parser): JsonBody applies the spec's rules to the text.

import { Buffer } from "node:buffer";
import http from "node:http";
import type { Socket } from "node:net";
import express, { type NextFunction, type Request, type Response } from "express";
import type { Container } from "../container";
import { ApiError } from "../core/errors";
import { runRequest, type RequestState } from "../core/http/context";
import type { Reply } from "../core/http/reply";
import { createCtx, parseQuery, type HeaderReader, type Route } from "../core/http/route";
import { HttpRules, normalizePath } from "../http/rules";
import type { Server } from "../runtime/cli";

/** What the front middleware works out for the rest of the chain (res.locals.taskly). */
interface Local {
  started: number;
  state: RequestState;
  ip: string;
  path: string;
  headers: HeaderReader;
  body: string;
}

function headerReader(req: http.IncomingMessage): HeaderReader {
  return {
    get(name: string) {
      const v = req.headers[name.toLowerCase()];
      return v === undefined ? null : Array.isArray(v) ? v.join(", ") : v;
    },
  };
}

function readText(req: http.IncomingMessage): Promise<string> {
  return new Promise((resolve, reject) => {
    const chunks: Buffer[] = [];
    req.on("data", (chunk: Buffer) => chunks.push(chunk));
    req.on("end", () => resolve(Buffer.concat(chunks).toString("utf8")));
    req.on("error", reject);
  });
}

function drain(req: http.IncomingMessage): Promise<void> {
  return new Promise((resolve) => {
    req.on("data", () => {});
    req.on("end", resolve);
    req.on("error", () => resolve());
    req.on("close", resolve);
  });
}

export function createExpressApp(c: Container, routes: readonly Route[]): express.Express {
  const rules = new HttpRules(routes, c.config, c.log);
  const app = express();
  app.disable("x-powered-by");
  app.disable("etag");
  app.set("strict routing", true); // trailing slashes are stripped up front
  app.set("case sensitive routing", true);
  app.set("query parser", parseQuery); // first value of each key, as in every adapter

  const local = (res: Response) => res.locals.taskly as Local;

  function send(req: Request, res: Response, reply: Reply) {
    const l = local(res);
    for (const [name, value] of Object.entries(reply.headers)) res.setHeader(name, value);
    const total = rules.decorate((k, v) => res.setHeader(k, v), l.headers.get("origin"), l.state, l.started);
    res.statusCode = reply.status;
    if (reply.body === null) {
      res.end();
    } else {
      res.setHeader("Content-Length", Buffer.byteLength(reply.body));
      res.end(req.method === "HEAD" ? undefined : reply.body); // HEAD: the GET's headers, no body
    }
    rules.logRequest(l.ip, req.method, l.path, reply.status, total);
  }

  // 1. Request state, trailing slashes, protocol limits and the method table.
  app.use((req: Request, res: Response, next: NextFunction) => {
    const started = performance.now();
    const raw = req.url;
    const q = raw.indexOf("?");
    const pathname = q < 0 ? raw : raw.slice(0, q);
    const path = normalizePath(pathname);
    if (path !== pathname) req.url = path + (q < 0 ? "" : raw.slice(q));
    const headers = headerReader(req);
    const state = rules.state(req.method);
    res.locals.taskly = { started, state, ip: rules.clientIp(headers, req.socket.remoteAddress), path, headers, body: "" } satisfies Local;

    let headerBytes = 0;
    for (let i = 0; i < req.rawHeaders.length; i += 2) headerBytes += req.rawHeaders[i]!.length + req.rawHeaders[i + 1]!.length + 4;
    const rejected = rules.screen({
      method: req.method,
      path,
      targetLength: raw.length,
      headers,
      headerBytes,
      headerCount: req.rawHeaders.length / 2,
    });
    if (rejected) {
      if (rejected.drain) void drain(req).then(() => send(req, res, rejected.reply));
      else send(req, res, rejected.reply);
      return;
    }
    runRequest(state, next); // the rest of the chain sees this request's state (core/http/context.ts)
  });

  // 2. The raw body, as text (its size was checked above; chunked bodies were refused).
  app.use(async (req: Request, res: Response, next: NextFunction) => {
    if (Number(req.headers["content-length"] ?? 0) > 0) local(res).body = await readText(req);
    next();
  });

  // 3. The routes. Express runs GET routes for HEAD too.
  for (const route of routes) {
    const method = route.method.toLowerCase() as "get" | "post" | "put" | "patch" | "delete";
    app[method](route.path, async (req: Request, res: Response) => {
      const l = local(res);
      const ctx = createCtx({
        method: req.method,
        path: l.path,
        params: req.params as Record<string, string>,
        query: req.query as Record<string, string | undefined>,
        headers: l.headers,
        ip: l.ip,
        rawBody: () => l.body,
      });
      send(req, res, await route.handler(ctx)); // a rejection goes to the error handler
    });
  }

  // 4. No route (the method table normally answers first), then errors.
  app.use((req: Request, res: Response) => send(req, res, ApiError.notFound().toReply()));
  app.use((err: unknown, req: Request, res: Response, next: NextFunction) => {
    if (res.headersSent) return next(err);
    const status = (err as { status?: unknown } | null)?.status;
    // Express's own client errors (e.g. a malformed %-escape in a path parameter).
    if (!(err instanceof ApiError) && typeof status === "number" && status >= 400 && status < 500) {
      return send(req, res, new ApiError(status, "Bad request.").toReply());
    }
    send(req, res, rules.errorReply(err));
  });

  return app;
}

const CLIENT_ERROR = (status: number, message: string) => {
  const body = JSON.stringify({ error: message });
  return (
    `HTTP/1.1 ${status} ${http.STATUS_CODES[status]}\r\nContent-Type: application/json\r\n` +
    `Content-Length: ${Buffer.byteLength(body)}\r\nConnection: close\r\n\r\n${body}`
  );
};

/** node:http with the Express app. */
export async function listenExpress(c: Container, routes: readonly Route[], opts: { reusePort: boolean }): Promise<Server> {
  const { config } = c;
  const server = http.createServer(createExpressApp(c, routes));
  server.keepAliveTimeout = config.idleTimeoutSecs * 1000;
  // Requests node:http's parser rejects (malformed, or headers over its 16 KiB limit).
  server.on("clientError", (err: NodeJS.ErrnoException, socket: Socket) => {
    if (err.code === "ECONNRESET" || !socket.writable) return socket.destroy();
    const tooLarge = err.code === "HPE_HEADER_OVERFLOW";
    socket.end(tooLarge ? CLIENT_ERROR(431, "Request headers too large.") : CLIENT_ERROR(400, "Bad request."));
  });
  await new Promise<void>((resolve, reject) => {
    server.once("error", reject);
    // reusePort: several processes on one port, the kernel spreads connections (Linux; Node 24).
    server.listen({ host: config.host, port: config.port, reusePort: opts.reusePort }, () => {
      server.off("error", reject);
      resolve();
    });
  });
  return {
    address: `${config.host}:${config.port}`,
    stop: () => new Promise<void>((resolve) => server.close(() => resolve())),
    kill: () => server.closeAllConnections(),
  };
}
