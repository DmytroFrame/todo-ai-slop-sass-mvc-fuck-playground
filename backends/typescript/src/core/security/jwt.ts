// HS256 access tokens (spec/README.md §1, "Access token").

import crypto from "node:crypto";

const HEADER = Buffer.from(JSON.stringify({ alg: "HS256", typ: "JWT" })).toString("base64url");
const MAX_TOKEN_LENGTH = 4096;

export interface AccessClaims {
  userId: number;
  sessionId: number;
}

const sign = (data: string, secret: string) => crypto.createHmac("sha256", secret).update(data).digest();

export function signAccessToken(userId: number, sessionId: number, now: number, ttl: number, secret: string): string {
  const payload = Buffer.from(
    JSON.stringify({ sub: String(userId), sid: String(sessionId), iat: now, exp: now + ttl, typ: "access" }),
  ).toString("base64url");
  return `${HEADER}.${payload}.${sign(`${HEADER}.${payload}`, secret).toString("base64url")}`;
}

/** Signature, exactly HS256, an unexpired `exp`, `typ` = access, numeric string ids. */
export function verifyAccessToken(token: string, secret: string, now: number): AccessClaims | null {
  if (!token || token.length > MAX_TOKEN_LENGTH) return null;
  const parts = token.split(".");
  if (parts.length !== 3) return null;
  const [header, payload, signature] = parts as [string, string, string];
  try {
    const expected = sign(`${header}.${payload}`, secret);
    const given = Buffer.from(signature, "base64url");
    if (given.length !== expected.length || !crypto.timingSafeEqual(given, expected)) return null;
    const h = JSON.parse(Buffer.from(header, "base64url").toString("utf8"));
    if (h?.alg !== "HS256") return null;
    const c = JSON.parse(Buffer.from(payload, "base64url").toString("utf8"));
    if (c?.typ !== "access" || typeof c.exp !== "number" || c.exp <= now) return null;
    if (typeof c.sub !== "string" || typeof c.sid !== "string" || !/^\d+$/.test(c.sub) || !/^\d+$/.test(c.sid)) return null;
    return { userId: Number(c.sub), sessionId: Number(c.sid) };
  } catch {
    return null;
  }
}
