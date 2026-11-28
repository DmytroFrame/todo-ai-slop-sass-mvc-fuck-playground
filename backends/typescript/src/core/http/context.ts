// Per-request state that lower layers need without threading it through every
// call: the client address, whether reads may use a replica, and timings for the
// Server-Timing header.

import { AsyncLocalStorage } from "node:async_hooks";

export interface RequestState {
  ip: string;
  /** GET/HEAD and no write yet: reads may go to a replica. */
  reading: boolean;
  dbMs: number;
  queries: number;
  hashMs: number;
}

const storage = new AsyncLocalStorage<RequestState>();

export function runRequest<T>(state: RequestState, fn: () => T): T {
  return storage.run(state, fn);
}

export function current(): RequestState | undefined {
  return storage.getStore();
}

export async function timed<T>(kind: "db" | "hash", fn: () => Promise<T>): Promise<T> {
  const started = performance.now();
  try {
    return await fn();
  } finally {
    const state = storage.getStore();
    if (state) {
      const ms = performance.now() - started;
      if (kind === "db") {
        state.dbMs += ms;
        state.queries++;
      } else {
        state.hashMs += ms;
      }
    }
  }
}
