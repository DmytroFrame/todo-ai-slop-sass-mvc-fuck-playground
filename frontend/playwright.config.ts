import { defineConfig, devices } from "@playwright/test";

/**
 * End-to-end tests against a real backend (C or Rust — same API).
 * Start the backend first, then:
 *
 *   API_TARGET=http://localhost:8080 BACKEND_LOG=/path/to/backend.log npm run e2e
 *
 * BACKEND_LOG is the backend's console output (EMAIL_BACKEND=console), used to
 * read verification links. `scripts/e2e.sh` does all of this for both backends.
 */
const port = Number(process.env.E2E_PORT ?? 3100);

export default defineConfig({
  testDir: "e2e",
  fullyParallel: true,
  retries: process.env.CI ? 1 : 0,
  reporter: process.env.CI ? "github" : "list",
  use: {
    baseURL: `http://localhost:${port}`,
    locale: "en-US",
    trace: "retain-on-failure",
  },
  projects: [{ name: "chromium", use: { ...devices["Desktop Chrome"] } }],
  webServer: {
    // The production build, served by `vite preview` with the same /api proxy as dev.
    command: `npx vite preview --port ${port} --strictPort`,
    url: `http://localhost:${port}`,
    reuseExistingServer: false,
    env: { API_TARGET: process.env.API_TARGET ?? "http://localhost:8080" },
  },
});
