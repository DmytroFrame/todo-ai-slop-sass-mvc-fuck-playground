// Reads (never verifies) the expiry of our own access token; the server verifies.

export function jwtExpiry(token: string): number | null {
  const payload = token.split(".")[1];
  if (!payload) return null;
  try {
    const json = atob(payload.replace(/-/g, "+").replace(/_/g, "/"));
    const exp = (JSON.parse(json) as { exp?: unknown }).exp;
    return typeof exp === "number" ? exp : null;
  } catch {
    return null;
  }
}

/** True if the token is missing, unreadable or expires within `skewSeconds`. */
export function isExpired(token: string | null, nowSeconds: number, skewSeconds = 30): boolean {
  if (!token) return true;
  const exp = jwtExpiry(token);
  return exp === null || exp - skewSeconds <= nowSeconds;
}
