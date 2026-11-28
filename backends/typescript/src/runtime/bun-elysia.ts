// Bun + Elysia (Bun.serve), Bun.SQL and bun:sqlite.   bin/taskly-api

import { listenElysia } from "../adapters/elysia";
import { bunDrivers } from "../core/db/drivers/bun";
import { run } from "./cli";

await run({
  name: "bun-elysia",
  drivers: bunDrivers,
  processes: "reuse-port", // Bun.serve({ reusePort }) on every platform Bun runs on
  listen: listenElysia,
});
