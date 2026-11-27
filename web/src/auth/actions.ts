import type { QueryClient } from "@tanstack/solid-query";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import type { components } from "~/api/schema";

import { SESSION_HEADERS, setAccessToken } from "./session";

type Session = components["schemas"]["Session"];

/** Store a session returned by login/signup/password change; the refresh token is in the cookie. */
export function startSession(session: Session, queryClient: QueryClient): void {
  queryClient.clear(); // never show the previous user's cached data
  setAccessToken(session.access_token);
}

export async function login(email: string, password: string): Promise<Session> {
  return unwrap(
    await api.POST("/api/v1/auth/login", { body: { email, password }, headers: SESSION_HEADERS }),
  );
}

export async function signup(email: string, password: string, fullName: string): Promise<Session> {
  return unwrap(
    await api.POST("/api/v1/auth/signup", {
      body: { email, password, ...(fullName ? { full_name: fullName } : {}) },
      headers: SESSION_HEADERS,
    }),
  );
}

/** End this browser's session (best effort) and drop all cached data. */
export async function logout(queryClient: QueryClient): Promise<void> {
  try {
    await api.POST("/api/v1/auth/logout", { headers: SESSION_HEADERS });
  } finally {
    setAccessToken(null);
    queryClient.clear();
  }
}

/** Forget the local session without calling the API (it is already gone server-side). */
export function endLocalSession(queryClient: QueryClient): void {
  setAccessToken(null);
  queryClient.clear();
}
