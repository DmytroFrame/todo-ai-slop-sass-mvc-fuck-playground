/**
 * Browser session.
 *
 * - Access token (JWT, 15 min) in localStorage, so a reload renders instantly.
 * - Refresh token in an httpOnly SameSite=Strict cookie set by the API and
 *   scoped to POST /api/v1/auth/refresh; JavaScript never sees it.
 *
 * Refresh tokens are single-use and the API treats a replayed one as theft
 * (revoking every session). Two tabs refreshing at once would trip that, so
 * refreshes are serialized across tabs with the Web Locks API, and a tab that
 * waited reuses the token another tab just obtained.
 */
import { createSignal } from "solid-js";

import { isExpired } from "~/lib/jwt";
import { readStorage, writeStorage } from "~/lib/storage";

const ACCESS_KEY = "taskly.access";
const LOCK_NAME = "taskly.refresh";
/** The refresh endpoint requires this header (CSRF defence for the cookie). */
const REFRESH_HEADERS = { "X-Requested-With": "taskly-web" } as const;

const [accessToken, setAccessTokenSignal] = createSignal<string | null>(readStorage(ACCESS_KEY));
export { accessToken };

export const nowSeconds = () => Math.floor(Date.now() / 1000);

export function setAccessToken(token: string | null): void {
  writeStorage(ACCESS_KEY, token);
  setAccessTokenSignal(token);
}

// Keep tabs in sync: a login, refresh or logout in one tab applies to all.
if (typeof window !== "undefined") {
  window.addEventListener("storage", (event) => {
    if (event.key === ACCESS_KEY || event.key === null) setAccessTokenSignal(readStorage(ACCESS_KEY));
  });
}

async function withRefreshLock<T>(fn: () => Promise<T>): Promise<T> {
  if (typeof navigator !== "undefined" && navigator.locks) {
    return navigator.locks.request(LOCK_NAME, fn);
  }
  return fn();
}

let inflight: Promise<boolean> | null = null;

/**
 * Get a fresh access token using the session cookie. Concurrent callers share
 * one request. Resolves false when there is no valid session.
 */
export function refreshSession(fetchImpl: typeof fetch = fetch): Promise<boolean> {
  if (inflight) return inflight;
  // The token this tab found unusable; anything newer in storage came from another tab.
  const stale = accessToken();
  inflight = withRefreshLock(async () => {
    // Another tab may have refreshed while we waited for the lock.
    const current = readStorage(ACCESS_KEY);
    if (current && current !== stale && !isExpired(current, nowSeconds())) {
      setAccessTokenSignal(current);
      return true;
    }
    let response: Response;
    try {
      response = await fetchImpl(new URL("/api/v1/auth/refresh", location.origin), {
        method: "POST",
        headers: REFRESH_HEADERS,
        credentials: "same-origin",
      });
    } catch {
      return false; // offline: keep the stored token, try again later
    }
    if (!response.ok) {
      if (response.status === 401) setAccessToken(null);
      return false;
    }
    const body = (await response.json()) as { access_token: string };
    setAccessToken(body.access_token);
    return true;
  }).finally(() => {
    inflight = null;
  });
  return inflight;
}

/** A usable access token, refreshing first if the stored one is (nearly) expired. */
export async function validAccessToken(fetchImpl: typeof fetch = fetch): Promise<string | null> {
  const token = accessToken();
  if (token && !isExpired(token, nowSeconds())) return token;
  return (await refreshSession(fetchImpl)) ? accessToken() : null;
}
