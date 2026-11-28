// Bun + Express 5 on Bun's node:http, Bun.SQL and bun:sqlite.   bin/taskly-api-bun-express

import { listenExpress } from "../adapters/express";
import { bunDrivers } from "../core/db/drivers/bun";
import { run } from "./cli";

await run({
  name: "bun-express",
  drivers: bunDrivers,
  // Bun's node:http ignores listen({ reusePort }) (a second process gets EADDRINUSE,
  // Bun 1.4.4 on Linux and macOS); its node:cluster shares the port with SO_REUSEPORT.
  processes: "cluster",
  listen: listenExpress,
});
