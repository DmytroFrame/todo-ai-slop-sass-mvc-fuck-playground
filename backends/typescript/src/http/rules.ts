// The cross-cutting HTTP rules of spec/README.md §6, written once for every adapter
// (src/adapters): protocol limits (431, 501, 413 after draining), 404/405 + Allow and
// bare OPTIONS from the route table, CORS, security headers, Server-Timing, trailing
// slashes, the client address and the request log line. Adapters feed it plain
// values and write what it returns with their framework.

import type { Config } from "../config";
import { ApiError } from "../core/errors";
import type { RequestState } from "../core/http/context";
import { noContent, type Reply } from "../core/http/reply";
import type { HeaderReader } from "../core/http/route";
import type { Logger } from "../core/log";

export const MAX_HEADER_BYTES = 16 * 1024;
export const MAX_HEADERS = 64;
/** A rejected body up to this size is read first, so the client gets our 413 instead of a reset. */
export const DRAIN_LIMIT = 8 * 1024 * 1024;

/** Literal paths before patterns, so /todos/clear-completed is not taken for /todos/:id. */
export function literalFirst<T extends { path: string }>(routes: readonly T[]): T[] {
  return [...routes].sort((a, b) => Number(a.path.includes(":")) - Number(b.path.includes(":")));
}

/** Which methods each route path accepts, for 405 + Allow and bare OPTIONS. */
export class MethodTable {
  private readonly table: { pattern: RegExp; methods: Set<string> }[] = [];

  constructor(routes: readonly { method: string; path: string }[]) {
    const byPath = new Map<string, { pattern: RegExp; methods: Set<string> }>();
    for (const route of literalFirst(routes)) {
      let entry = byPath.get(route.path);
      if (!entry) {
        const source = route.path.replace(/[.*+?^${}()|[\]\\]/g, "\\$&").replace(/:[A-Za-z_]+/g, "[^/]+");
        byPath.set(route.path, (entry = { pattern: new RegExp(`^${source}$`), methods: new Set() }));
      }
      entry.methods.add(route.method);
      if (route.method === "GET") entry.methods.add("HEAD");
    }
    this.table = [...byPath.values()];
  }

  /** The methods `path` accepts; null when no route has that path. */
  allowed(path: string): ReadonlySet<string> | null {
    return this.table.find((t) => t.pattern.test(path))?.methods ?? null;
  }
}

/** What the rules need to know about a request before it is routed. */
export interface Incoming {
  method: string;
  /** Normalized path (normalizePath). */
  path: string;
  /** Length of the request target (path and query) as sent. */
  targetLength: number;
  headers: HeaderReader;
  /** Sum over the header lines of name + value + 4 (": " and CRLF). */
  headerBytes: number;
  headerCount: number;
}

export interface Rejection {
  reply: Reply;
  /** Read and discard the body before replying (it fits in DRAIN_LIMIT). */
  drain: boolean;
}

/** Strip trailing slashes: /api/v1/plans/ is /api/v1/plans. */
export function normalizePath(path: string): string {
  return path.length > 1 && path.endsWith("/") ? path.replace(/\/+$/, "") || "/" : path;
}

/** name + value + 4 per header line, and the count, from name/value pairs. */
export function measureHeaders(pairs: Iterable<[string, string]>): { bytes: number; count: number } {
  let bytes = 0;
  let count = 0;
  for (const [k, v] of pairs) {
    bytes += k.length + v.length + 4;
    count++;
  }
  return { bytes, count };
}

export class HttpRules {
  readonly methods: MethodTable;

  constructor(
    routes: readonly { method: string; path: string }[],
    private readonly config: Config,
    private readonly log: Logger,
  ) {
    this.methods = new MethodTable(routes);
  }

  /** The per-request state lower layers read (core/http/context.ts). */
  state(method: string): RequestState {
    return { reading: method === "GET" || method === "HEAD", dbMs: 0, queries: 0, hashMs: 0 };
  }

  /** The client address: the first X-Forwarded-For hop when TRUST_PROXY is on, else the peer. */
  clientIp(headers: HeaderReader, peer: string | undefined): string {
    if (this.config.trustProxy) {
      const forwarded = headers.get("x-forwarded-for")?.split(",")[0]?.trim();
      if (forwarded && forwarded.length < 64) return forwarded;
    }
    return peer || "unknown";
  }

  /** Answers the request without routing it, or null to route it. HEAD is routed as GET. */
  screen(req: Incoming): Rejection | null {
    const size = req.method.length + req.targetLength + req.headerBytes;
    if (size > MAX_HEADER_BYTES || req.headerCount > MAX_HEADERS) return protocolError(431, "Request headers too large.");
    if (req.headers.get("transfer-encoding") !== null) return protocolError(501, "Chunked request bodies are not supported.");
    const length = Number(req.headers.get("content-length") ?? 0);
    if (length > this.config.maxBodyBytes) {
      return { ...protocolError(413, "Request body too large."), drain: length <= this.config.maxBodyBytes + DRAIN_LIMIT };
    }

    const methods = this.methods.allowed(req.path);
    const preflight = req.method === "OPTIONS" && req.headers.get("access-control-request-method") !== null;
    if (req.method === "OPTIONS" && methods) return { reply: noContent(), drain: false }; // CORS headers come in decorate
    if (preflight || !methods) return { reply: ApiError.notFound().toReply(), drain: false };
    if (!methods.has(req.method)) {
      const reply = new ApiError(405, "Method not allowed.").header("Allow", [...methods].join(", ")).toReply();
      return { reply, drain: false };
    }
    return null;
  }

  /** The reply for an error a handler threw. */
  errorReply(err: unknown): Reply {
    if (err instanceof ApiError) return err.toReply();
    this.log.error({ err: err instanceof Error ? err.stack : String(err) }, "unhandled error");
    return ApiError.internal().toReply();
  }

  /** Adds the headers every response gets through `set`; returns the request's total ms. */
  decorate(set: (name: string, value: string) => void, origin: string | null, state: RequestState, started: number): number {
    const { config } = this;
    set("X-Content-Type-Options", "nosniff");
    set("Cache-Control", "no-store");
    if (config.corsAllowOrigin && origin && (config.corsAllowOrigin === "*" || config.corsAllowOrigin === origin)) {
      set("Access-Control-Allow-Origin", config.corsAllowOrigin === "*" ? "*" : origin);
      set("Vary", "Origin");
      set("Access-Control-Allow-Headers", "Authorization, Content-Type");
      set("Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE, OPTIONS");
      set("Access-Control-Max-Age", "600");
    }
    const total = performance.now() - started;
    if (config.serverTiming) {
      const rest = Math.max(0, total - state.dbMs - state.hashMs);
      set(
        "Server-Timing",
        `db;dur=${state.dbMs.toFixed(3)};desc="${state.queries} queries", hash;dur=${state.hashMs.toFixed(3)}, ` +
          `app;dur=${rest.toFixed(3)}, total;dur=${total.toFixed(3)}`,
      );
    }
    return total;
  }

  logRequest(ip: string, method: string, path: string, status: number, ms: number) {
    this.log.info(`${ip} ${method} ${path} ${status} ${ms.toFixed(1)}ms`);
  }
}

function protocolError(status: number, message: string): Rejection {
  return { reply: new ApiError(status, message).header("Connection", "close").toReply(), drain: false };
}
