// In-process fixed-window rate limiter (spec/README.md §5). State is per process.

const WINDOW = 60;
const MAX_KEYS = 100_000;

export class RateLimiter {
  private readonly windows = new Map<string, { start: number; count: number }>();

  /** null if allowed, otherwise the seconds to wait. */
  check(key: string, limit: number, now: number): number | null {
    if (limit === 0) return null;
    const start = now - (now % WINDOW);
    if (this.windows.size >= MAX_KEYS) {
      for (const [k, w] of this.windows) if (w.start !== start) this.windows.delete(k);
    }
    let w = this.windows.get(key);
    if (!w || w.start !== start) {
      w = { start, count: 0 };
      this.windows.set(key, w);
    }
    if (w.count >= limit) return start + WINDOW - now;
    w.count++;
    return null;
  }
}
