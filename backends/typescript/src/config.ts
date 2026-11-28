// Configuration from the environment (spec/README.md §8). Every problem is
// reported at once, then the process exits.

import os from "node:os";

export type EmailBackend = "console" | "smtp";

export interface Config {
  debug: boolean;
  host: string;
  port: number;
  databaseUrl: string;
  databaseReadUrl: string | null;
  readAfterWriteSecs: number;
  dbPoolSize: number;
  /** PROCESSES: serving processes sharing the port (one event loop each). */
  processes: number;
  jwtSecret: string;
  accessTokenTtl: number;
  argon2: { memoryKib: number; iterations: number; parallelism: number };
  hashConcurrency: number;
  cookieSecure: boolean;
  appUrl: string;
  siteName: string;
  emailBackend: EmailBackend;
  smtpUrl: string | null;
  smtpUser: string | null;
  smtpPassword: string | null;
  smtpTls: boolean;
  emailFrom: string;
  authRateLimit: number;
  trustProxy: boolean;
  corsAllowOrigin: string | null;
  maxBodyBytes: number;
  idleTimeoutSecs: number;
  logLevel: string;
  serverTiming: boolean;
}

export class ConfigError extends Error {
  constructor(readonly problems: string[]) {
    super(problems.join("; "));
  }
}

export function loadConfig(env: Record<string, string | undefined> = process.env): Config {
  const problems: string[] = [];
  const str = (name: string) => {
    const v = env[name];
    return v === undefined || v === "" ? null : v;
  };
  const bool = (name: string, fallback: boolean) => {
    const v = str(name);
    if (v === null) return fallback;
    if (["1", "true", "yes", "on"].includes(v.toLowerCase())) return true;
    if (["0", "false", "no", "off"].includes(v.toLowerCase())) return false;
    problems.push(`${name} must be a boolean (1/0, true/false)`);
    return fallback;
  };
  const int = (name: string, fallback: number, min: number, max: number) => {
    const v = str(name);
    if (v === null) return fallback;
    const n = /^-?\d+$/.test(v) ? Number(v) : NaN;
    if (!Number.isSafeInteger(n) || n < min || n > max) {
      problems.push(`${name} must be an integer in [${min}, ${max}]`);
      return fallback;
    }
    return n;
  };

  const debug = bool("DEBUG", false);
  let jwtSecret = str("JWT_SECRET");
  if (jwtSecret === null) {
    if (debug) jwtSecret = "dev-insecure-jwt-secret-change-me-please-0123456789";
    else problems.push("JWT_SECRET must be set when DEBUG is off");
  } else if (jwtSecret.length < 32) {
    problems.push("JWT_SECRET must be at least 32 characters");
  }

  const emailBackend = str("EMAIL_BACKEND") ?? "console";
  if (emailBackend !== "console" && emailBackend !== "smtp") problems.push("EMAIL_BACKEND must be 'console' or 'smtp'");
  const smtpUrl = str("SMTP_URL");
  if (emailBackend === "smtp" && smtpUrl === null) problems.push("SMTP_URL is required when EMAIL_BACKEND=smtp");

  const databaseUrl = str("DATABASE_URL") ?? "postgresql://taskly:taskly@localhost:5432/taskly_bun";
  if (!databaseUrl.startsWith("postgres") && !databaseUrl.startsWith("sqlite:///")) {
    problems.push("DATABASE_URL must start with postgresql:// or sqlite:///");
  }
  const databaseReadUrl = str("DATABASE_READ_URL");
  if (databaseReadUrl !== null && !(databaseUrl.startsWith("postgres") && databaseReadUrl.startsWith("postgres"))) {
    problems.push("DATABASE_READ_URL needs PostgreSQL for both URLs");
  }

  const workers = int("WORKERS", 16, 1, 4096);
  const config: Config = {
    debug,
    host: str("HOST") ?? "0.0.0.0",
    port: int("PORT", 8080, 1, 65535),
    databaseUrl,
    databaseReadUrl,
    readAfterWriteSecs: int("READ_AFTER_WRITE_SECONDS", 2, 0, 3600),
    // One event loop: WORKERS only sizes the connection pool, like the other backends.
    dbPoolSize: int("DB_POOL_SIZE", workers, 1, 1024),
    processes: int("PROCESSES", 1, 1, 256),
    jwtSecret: jwtSecret ?? "",
    accessTokenTtl: int("ACCESS_TOKEN_TTL", 900, 30, 24 * 3600),
    argon2: {
      memoryKib: int("ARGON2_MEMORY_KIB", 19456, 8, 4 * 1024 * 1024),
      iterations: int("ARGON2_ITERATIONS", 2, 1, 100),
      parallelism: int("ARGON2_PARALLELISM", 1, 1, 64),
    },
    hashConcurrency: int("HASH_CONCURRENCY", os.availableParallelism(), 1, 1024),
    cookieSecure: bool("COOKIE_SECURE", !debug),
    appUrl: (str("APP_URL") ?? "http://localhost:3000").replace(/\/+$/, ""),
    siteName: str("SITE_NAME") ?? "Taskly",
    emailBackend: emailBackend as EmailBackend,
    smtpUrl,
    smtpUser: str("SMTP_USER"),
    smtpPassword: str("SMTP_PASSWORD"),
    smtpTls: bool("SMTP_TLS", true),
    emailFrom: str("EMAIL_FROM") ?? "noreply@localhost",
    authRateLimit: int("AUTH_RATE_LIMIT", 30, 0, 100_000),
    trustProxy: bool("TRUST_PROXY", false),
    corsAllowOrigin: str("CORS_ALLOW_ORIGIN"),
    maxBodyBytes: int("MAX_BODY_BYTES", 1024 * 1024, 1024, 64 * 1024 * 1024),
    idleTimeoutSecs: int("IDLE_TIMEOUT", 10, 1, 255),
    logLevel: (str("LOG_LEVEL") ?? "info").toLowerCase(),
    serverTiming: bool("SERVER_TIMING", false),
  };
  if (problems.length) throw new ConfigError(problems);
  return config;
}
