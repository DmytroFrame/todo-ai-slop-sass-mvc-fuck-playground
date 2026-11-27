import { useQuery } from "@tanstack/solid-query";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import type { components } from "~/api/schema";
import { accessToken } from "~/auth/session";

export type Me = components["schemas"]["Me"];
export type Plan = components["schemas"]["Plan"];
export type ApiToken = components["schemas"]["ApiToken"];

export const keys = {
  me: ["me"] as const,
  plans: ["plans"] as const,
  tokens: ["tokens"] as const,
  sessions: ["sessions"] as const,
};

/** The signed-in user with plan and usage; disabled while logged out. */
export function useMe() {
  return useQuery(() => ({
    queryKey: keys.me,
    queryFn: async () => unwrap(await api.GET("/api/v1/me")),
    enabled: !!accessToken(),
    staleTime: 30_000,
  }));
}

export function usePlans() {
  return useQuery(() => ({
    queryKey: keys.plans,
    queryFn: async () => unwrap(await api.GET("/api/v1/plans")).plans,
    staleTime: 10 * 60_000,
  }));
}
