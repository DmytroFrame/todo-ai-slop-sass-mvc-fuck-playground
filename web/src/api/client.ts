import createClient from "openapi-fetch";

import { SESSION_HEADERS, refreshSession, setAccessToken, validAccessToken } from "~/auth/session";

import { NetworkError } from "./errors";
import type { paths } from "./schema";

// Public endpoints, and those that manage the session themselves: never attach or refresh tokens.
const NO_AUTH_ENDPOINTS = new Set([
  "/api/v1/auth/login",
  "/api/v1/auth/signup",
  "/api/v1/auth/refresh",
  "/api/v1/auth/verify-email",
  "/api/v1/auth/password-reset",
  "/api/v1/auth/password-reset/confirm",
  "/api/v1/plans",
  "/healthz",
]);

/**
 * fetch with authentication: attaches the access token (refreshing it first if
 * it is about to expire) and, on a 401, refreshes once and retries.
 */
export function createAuthFetch(baseFetch: typeof fetch = (...args) => fetch(...args)): typeof fetch {
  return async (input, init) => {
    // Resolve relative URLs explicitly so this works outside the browser too (tests).
    const original = new Request(typeof input === "string" ? new URL(input, location.origin) : input, init);
    const path = new URL(original.url, location.origin).pathname;
    const send = async (token: string | null) => {
      const request = original.clone();
      if (token) request.headers.set("Authorization", `Bearer ${token}`);
      // Every auth call opts into cookie sessions; harmless elsewhere.
      for (const [k, v] of Object.entries(SESSION_HEADERS)) request.headers.set(k, v);
      try {
        return await baseFetch(request);
      } catch {
        throw new NetworkError();
      }
    };

    if (NO_AUTH_ENDPOINTS.has(path)) return send(null);

    let response = await send(await validAccessToken(baseFetch));
    if (response.status === 401) {
      if (await refreshSession(baseFetch)) {
        response = await send(await validAccessToken(baseFetch));
      }
      if (response.status === 401) setAccessToken(null); // session is gone: show login
    }
    return response;
  };
}

export const api = createClient<paths>({ baseUrl: "", fetch: createAuthFetch() });
