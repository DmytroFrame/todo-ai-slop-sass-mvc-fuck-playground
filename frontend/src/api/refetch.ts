import type { QueryClient, QueryKey } from "@tanstack/solid-query";

/**
 * Re-read server state after a mutation.
 *
 * `invalidateQueries` alone is not enough: if a query's *first* fetch is still in
 * flight, TanStack Query reuses that request instead of starting a new one, and
 * the response may predate the mutation (e.g. GET /me racing POST /verify-email).
 * Cancelling first guarantees the data is read after the mutation committed.
 */
export async function refetchAfterMutation(queryClient: QueryClient, queryKey: QueryKey): Promise<void> {
  await queryClient.cancelQueries({ queryKey });
  await queryClient.invalidateQueries({ queryKey });
}
