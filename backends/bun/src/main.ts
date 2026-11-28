// The standard backend CLI (spec/README.md §7): migrate | serve | make-admin <email>.

import { resolve } from "node:path";
import { createFetch, DRAIN_LIMIT } from "./app";
import { ConfigError, loadConfig, type Config } from "./config";
import { createContainer } from "./container";
import { Databases } from "./core/db";
import { loadMigrations, migrate } from "./core/db/migrate";
import { createLogger, type Logger } from "./core/log";

const SHUTDOWN_GRACE_MS = 15_000;
const specDir = process.env.TASKLY_SPEC_DIR ?? resolve(import.meta.dir, "../../../spec");

async function applyMigrations(dbs: Databases, log: Logger) {
  const engine = dbs.primary.engine;
  for (const name of await migrate(dbs.primary, loadMigrations(specDir, engine))) log.info(`applied migration ${name}`);
}

async function makeAdmin(dbs: Databases, raw: string) {
  const email = raw.trim().toLowerCase();
  const changed = await dbs.primary.run("UPDATE users SET is_admin = TRUE WHERE email = $1", [email]);
  if (changed !== 1) {
    console.error(`no user with email ${email}`);
    return 1;
  }
  console.log(`${email} is now an admin`);
  return 0;
}

/** PROCESSES > 1: the parent migrated; it runs N children on one port and passes signals on. */
async function supervise(config: Config, log: Logger): Promise<number> {
  const children = Array.from({ length: config.processes }, () =>
    Bun.spawn([process.execPath, "run", import.meta.path, "serve"], {
      env: { ...process.env, TASKLY_CHILD: "1" },
      stdio: ["ignore", "inherit", "inherit"],
    }),
  );
  log.info(`started ${children.length} processes`);
  for (const signal of ["SIGTERM", "SIGINT"] as const) {
    process.once(signal, () => children.forEach((child) => child.kill(signal)));
  }
  const codes = await Promise.all(children.map((child) => child.exited));
  return codes.find((code) => code !== 0) ?? 0;
}

async function serve(config: Config, log: Logger, dbs: Databases) {
  const c = createContainer(config, log, dbs);
  const fetch = createFetch(c);
  if (config.debug) log.warn("DEBUG mode is on; do not use in production");
  const server = Bun.serve({
    hostname: config.host,
    port: config.port,
    maxRequestBodySize: config.maxBodyBytes + DRAIN_LIMIT, // app.ts answers 413 above MAX_BODY_BYTES
    idleTimeout: config.idleTimeoutSecs,
    reusePort: config.processes > 1, // the kernel spreads connections over the processes
    fetch(req, srv) {
      const forwarded = config.trustProxy ? req.headers.get("x-forwarded-for")?.split(",")[0]?.trim() : undefined;
      const ip = forwarded && forwarded.length < 64 ? forwarded : (srv.requestIP(req)?.address ?? "unknown");
      return fetch(req, ip);
    },
  });
  log.info(`listening on ${server.hostname}:${server.port}`);

  await new Promise<void>((done) => {
    const stop = async () => {
      log.info("shutting down, finishing in-flight requests");
      const timer = setTimeout(() => server.stop(true), SHUTDOWN_GRACE_MS);
      await server.stop();
      clearTimeout(timer);
      await c.mailer.drain();
      done();
    };
    process.once("SIGTERM", stop);
    process.once("SIGINT", stop);
  });
}

async function main(argv: string[]): Promise<number> {
  const [command = "serve", arg] = argv;
  if (!["serve", "migrate", "make-admin"].includes(command) || (command === "make-admin" && !arg)) {
    console.error("usage: taskly-api [serve | migrate | make-admin <email>]");
    return 2;
  }
  let config: Config;
  try {
    config = loadConfig();
  } catch (err) {
    if (!(err instanceof ConfigError)) throw err;
    for (const p of err.problems) console.error(`config: ${p}`);
    return 1;
  }
  const log = createLogger(config.logLevel);
  // Commands always talk to the primary; only `serve` reads from replicas.
  const dbs = Databases.open(config, { replicas: command === "serve" });
  try {
    if (command === "make-admin") return await makeAdmin(dbs, arg!);
    const child = process.env.TASKLY_CHILD === "1";
    if (!child) await applyMigrations(dbs, log);
    if (command === "migrate") {
      log.info("migrations applied");
      return 0;
    }
    if (config.processes > 1 && !child) return await supervise(config, log);
    await serve(config, log, dbs);
    return 0;
  } catch (err) {
    log.error({ err: err instanceof Error ? err.message : String(err) }, "failed");
    return 1;
  } finally {
    await dbs.close();
    log.flush();
  }
}

process.exit(await main(process.argv.slice(2)));
