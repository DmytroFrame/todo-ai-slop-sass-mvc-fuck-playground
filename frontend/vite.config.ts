/// <reference types="vitest/config" />
import { fileURLToPath, URL } from "node:url";
import { defineConfig } from "vite";
import solid from "vite-plugin-solid";

// Dev server and `vite preview` proxy the API so the app is same-origin with it:
// no CORS preflights, and the SameSite=Strict session cookie just works.
// Point API_TARGET at either backend (C on :8080 by default, Rust on any port).
const apiTarget = process.env.API_TARGET ?? "http://localhost:8080";
const proxy = {
  "/api": { target: apiTarget, changeOrigin: false },
  "/healthz": { target: apiTarget, changeOrigin: false },
};

export default defineConfig({
  plugins: [solid()],
  resolve: {
    alias: { "~": fileURLToPath(new URL("./src", import.meta.url)) },
  },
  server: { port: 3000, proxy },
  preview: { port: 3000, proxy },
  build: {
    target: "es2022",
    // Every supported browser has native modulepreload; skip the polyfill.
    modulePreload: { polyfill: false },
  },
  test: {
    environment: "jsdom",
    include: ["src/**/*.test.{ts,tsx}"],
  },
});
