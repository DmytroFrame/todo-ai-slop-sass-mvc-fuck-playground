import type { QueryClient } from "@tanstack/solid-query";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import type { components } from "~/api/schema";

import { setAccessToken } from "./session";

/** Login/signup result; the refresh token arrives as an httpOnly cookie, never in JSON. */
type LoginResult = components["schemas"]["LoginResult"];

export function startSession(session: LoginResult, queryClient: QueryClient): void {
  queryClient.clear(); // never show the previous user's cached data
  setAccessToken(session.access_token);
}

export async function login(email: string, password: string): Promise<LoginResult> {
  return unwrap(await api.POST("/api/v1/auth/login", { body: { email, password } }));
}

export async function signup(email: string, password: string, fullName: string): Promise<LoginResult> {
  return unwrap(
    await api.POST("/api/v1/auth/signup", {
      body: { email, password, ...(fullName ? { full_name: fullName } : {}) },
    }),
  );
}

/** End this session (best effort; the API also expires the cookie) and drop all cached data. */
export async function logout(queryClient: QueryClient): Promise<void> {
  try {
    await api.DELETE("/api/v1/sessions/current");
  } finally {
    endLocalSession(queryClient);
  }
}

/** Forget the local session without calling the API (it is already gone server-side). */
export function endLocalSession(queryClient: QueryClient): void {
  setAccessToken(null);
  queryClient.clear();
}
