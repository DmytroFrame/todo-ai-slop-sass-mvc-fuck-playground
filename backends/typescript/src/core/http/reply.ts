// What a handler returns: a framework-neutral response. The adapters (src/adapters)
// write it with their framework; src/http/rules.ts adds the headers every response gets.

/** Header name (as sent) → value; a list for headers sent several times (Set-Cookie). */
export type ReplyHeaders = Record<string, string | string[]>;

export interface Reply {
  status: number;
  headers: ReplyHeaders;
  /** Text (JSON) or nothing. */
  body: string | null;
}

/** Append a header value, keeping earlier ones (Set-Cookie may repeat). */
export function addHeader(headers: ReplyHeaders, name: string, value: string): void {
  const prev = headers[name];
  headers[name] = prev === undefined ? value : Array.isArray(prev) ? [...prev, value] : [prev, value];
}

function copy(headers?: ReplyHeaders): ReplyHeaders {
  const out: ReplyHeaders = {};
  if (headers) for (const [k, v] of Object.entries(headers)) out[k] = Array.isArray(v) ? [...v] : v;
  return out;
}

export function json(body: unknown, status = 200, headers?: ReplyHeaders): Reply {
  const h = copy(headers);
  h["Content-Type"] = "application/json";
  return { status, headers: h, body: JSON.stringify(body) };
}

export function noContent(headers?: ReplyHeaders): Reply {
  return { status: 204, headers: copy(headers), body: null };
}

/** Attach Set-Cookie to a reply. */
export function withCookie(reply: Reply, cookie: string): Reply {
  addHeader(reply.headers, "Set-Cookie", cookie);
  return reply;
}
