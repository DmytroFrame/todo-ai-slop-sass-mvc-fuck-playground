// Structured logs to stderr (pino). LOG_LEVEL=warn silences the per-request line.

import pino from "pino";

export type Logger = pino.Logger;

export function createLogger(level: string): Logger {
  const known = ["trace", "debug", "info", "warn", "error", "fatal", "silent"];
  return pino(
    { level: known.includes(level) ? level : level === "warning" ? "warn" : "info", base: undefined },
    pino.destination({ fd: 2, sync: false }),
  );
}
