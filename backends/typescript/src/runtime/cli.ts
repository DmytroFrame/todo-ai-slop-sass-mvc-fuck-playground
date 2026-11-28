// The standard backend CLI (spec/README.md §7), shared by every runtime entry point:
//   migrate | serve | make-admin <email>
// An entry point (src/runtime/*.ts) says how to open databases and how to listen;
// everything else — config, migrations, PROCESSES, graceful shutdown — is here.

import { spawn } from "node:child_process";
import cluster from "node:cluster";
import { existsSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { ConfigError, loadConfig, type Config } from "../config";
import { createContainer, type Container } from "../container";
import { Databases, type DbDrivers } from "../core/db";
import { loadMigrations, migrate } from "../core/db/migrate";
import type { Route } from "../core/http/route";
import { createLogger, type Logger } from "../core/log";
import { apiRoutes } from "../http/routes";

const SHUTDOWN_GRACE_MS = 15_000;

export interface Server {
  /** host:port, for the log. */
  address: string;
  /** Stop accepting; resolves when in-flight requests are done. */
  stop(): Promise<void>;
  /** Drop every open connection (after the grace period). */
  kill(): void;
}

export interface Runtime {
  /** "bun-elysia", "bun-express", "node-express": for the log. */
  name: string;
  drivers: DbDrivers;
  /** How PROCESSES > 1 share the port: child processes listening with reusePort, or
   * node:cluster (the workers' listen goes through the primary). */
  processes: "reuse-port" | "cluster";
  listen(c: Container, routes: Route[], opts: { reusePort: boolean }): Server | Promise<Server>;
}

/** spec/ next to backends/: found from the package root, which works from src/ and dist/. */
function specDir(): string {
  if (process.env.TASKLY_SPEC_DIR) return process.env.TASKLY_SPEC_DIR;
  let dir = dirname(fileURLToPath(import.meta.url));
  while (!existsSync(join(dir, "package.json")) && dirname(dir) !== dir) dir = dirname(dir);
  return resolve(dir, "../../spec");
}

async function applyMigrations(dbs: Databases, log: Logger) {
  const engine = dbs.primary.engine;
  for (const name of await migrate(dbs.primary, loadMigrations(specDir(), engine))) log.info(`applied migration ${name}`);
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

interface Child {
  kill(signal: NodeJS.Signals): void;
  exited: Promise<number>;
}

function startChild(mode: Runtime["processes"]): Child {
  const env = { ...process.env, TASKLY_CHILD: "1" };
  if (mode === "cluster") {
    const worker = cluster.fork(env);
    return {
      kill: (signal) => worker.process.kill(signal),
      exited: new Promise((done) => worker.once("exit", (code) => done(code ?? 1))),
    };
  }
  const child = spawn(process.execPath, [...process.execArgv, process.argv[1]!, "serve"], {
    env,
    stdio: ["ignore", "inherit", "inherit"],
  });
  return {
    kill: (signal) => child.kill(signal),
    exited: new Promise((done) => child.once("exit", (code) => done(code ?? 1))),
  };
}

/** PROCESSES > 1: the parent migrated; it runs N children on one port and passes signals on. */
async function supervise(runtime: Runtime, config: Config, log: Logger): Promise<number> {
  if (runtime.processes === "cluster") cluster.setupPrimary({ args: ["serve"] });
  const children = Array.from({ length: config.processes }, () => startChild(runtime.processes));
  log.info(`started ${children.length} processes (${runtime.processes})`);
  for (const signal of ["SIGTERM", "SIGINT"] as const) {
    process.once(signal, () => children.forEach((child) => child.kill(signal)));
  }
  const codes = await Promise.all(children.map((child) => child.exited));
  return codes.find((code) => code !== 0) ?? 0;
}

async function serve(runtime: Runtime, config: Config, log: Logger, dbs: Databases) {
  const c = createContainer(config, log, dbs);
  if (config.debug) log.warn("DEBUG mode is on; do not use in production");
  // A cluster worker's listen goes through the primary; separate processes need reusePort.
  const reusePort = config.processes > 1 && runtime.processes === "reuse-port";
  const server = await runtime.listen(c, apiRoutes(c), { reusePort });
  log.info(`listening on ${server.address} (${runtime.name}, ${runtime.drivers.name})`);

  await new Promise<void>((done) => {
    const stop = async () => {
      log.info("shutting down, finishing in-flight requests");
      const timer = setTimeout(() => server.kill(), SHUTDOWN_GRACE_MS);
      await server.stop();
      clearTimeout(timer);
      await c.mailer.drain();
      done();
    };
    process.once("SIGTERM", stop);
    process.once("SIGINT", stop);
  });
}

async function main(runtime: Runtime, argv: string[]): Promise<number> {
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
  const dbs = Databases.open(runtime.drivers, config, { replicas: command === "serve" });
  try {
    if (command === "make-admin") return await makeAdmin(dbs, arg!);
    const child = process.env.TASKLY_CHILD === "1";
    if (!child) await applyMigrations(dbs, log);
    if (command === "migrate") {
      log.info("migrations applied");
      return 0;
    }
    if (config.processes > 1 && !child) return await supervise(runtime, config, log);
    await serve(runtime, config, log, dbs);
    return 0;
  } catch (err) {
    log.error({ err: err instanceof Error ? err.message : String(err) }, "failed");
    return 1;
  } finally {
    await dbs.close();
    log.flush();
  }
}

export async function run(runtime: Runtime): Promise<never> {
  process.exit(await main(runtime, process.argv.slice(2)));
}
