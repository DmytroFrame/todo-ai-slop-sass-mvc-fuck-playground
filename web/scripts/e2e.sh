#!/usr/bin/env bash
# Run the browser e2e suite against one backend binary (C or Rust — same API).
#
#   scripts/e2e.sh <path-to-taskly-api> <postgres-url>
#
# Starts the backend on a free port with console emails, builds the web app,
# runs Playwright through `vite preview`'s /api proxy, then stops the backend.
set -euo pipefail

BIN=${1:?usage: e2e.sh <path-to-taskly-api> <postgres-url>}
DB=${2:?usage: e2e.sh <path-to-taskly-api> <postgres-url>}
cd "$(dirname "$0")/.."

PORT=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
LOG=$(mktemp -t taskly-e2e-backend.XXXXXX)

DEBUG=1 DATABASE_URL="$DB" HOST=127.0.0.1 PORT="$PORT" WORKERS=8 \
  PASSWORD_ITERATIONS=1000 ARGON2_MEMORY_KIB=1024 ARGON2_ITERATIONS=1 \
  AUTH_RATE_LIMIT=10000 EMAIL_BACKEND=console \
  "$BIN" serve >"$LOG" 2>&1 &
BACKEND=$!
trap 'kill "$BACKEND" 2>/dev/null; wait "$BACKEND" 2>/dev/null || true' EXIT

for _ in $(seq 1 100); do
  curl -sf "http://127.0.0.1:$PORT/healthz" >/dev/null && break
  sleep 0.1
done

npx vite build --logLevel warn
API_TARGET="http://127.0.0.1:$PORT" BACKEND_LOG="$LOG" npx playwright test "${@:3}"
