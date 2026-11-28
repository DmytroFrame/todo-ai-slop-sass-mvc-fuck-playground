// Random tokens and digests (spec/README.md §1).

import crypto from "node:crypto";

/** `prefix` + base64url(32 random bytes): rt_… refresh, tk_… API tokens, email links. */
export function randomToken(prefix = ""): string {
  return prefix + crypto.randomBytes(32).toString("base64url");
}

/** Lowercase hex SHA-256: how every token is stored. */
export function sha256Hex(input: string): string {
  return crypto.createHash("sha256").update(input).digest("hex");
}
