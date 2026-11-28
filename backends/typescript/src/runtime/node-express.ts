// Node.js + Express 5 on node:http, postgres.js and node:sqlite.   bin/taskly-api-node-express
// Runs as a bundle: bun build src/runtime/node-express.ts --target=node (README.md).

import { listenExpress } from "../adapters/express";
import { nodeDrivers } from "../core/db/drivers/node";
import { run } from "./cli";

await run({
  name: "node-express",
  drivers: nodeDrivers,
  // listen({ reusePort }) needs Linux (Node 24); elsewhere libuv says ENOTSUP, so the
  // processes share the port through node:cluster instead.
  processes: process.platform === "linux" ? "reuse-port" : "cluster",
  listen: listenExpress,
});
