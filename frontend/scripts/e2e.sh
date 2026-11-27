#!/usr/bin/env bash
# Run the browser e2e suite against one backend executable (C, Rust or Django — same API).
#
#   scripts/e2e.sh <path-to-taskly-api> <database-url>
#
# Starts the backend on a free port with console emails, builds the web app,
# runs Playwright through `vite preview`'s /api proxy, then stops the backend.
set -euo pipefail

BIN=${1:?usage: e2e.sh <path-to-taskly-api> <database-url>}
DB=${2:?usage: e2e.sh <path-to-taskly-api> <database-url>}
BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"
cd "$(dirname "$0")/.."

# Create a missing PostgreSQL database (SQLite files are created by `migrate`).
if [[ $DB == postgres* ]]; then
  server=${DB%/*} name=${DB##*/}
  psql "$server/postgres" -Xqtc "SELECT 1 FROM pg_database WHERE datname = '$name'" | grep -q 1 \
    || psql "$server/postgres" -Xqc "CREATE DATABASE \"$name\""
fi

PORT=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
LOG=$(mktemp -t taskly-e2e-backend.XXXXXX)

# The same variables are inherited by Playwright, so `make-admin` reaches the same database.
export DEBUG=1 DATABASE_URL="$DB" HOST=127.0.0.1 PORT="$PORT" WORKERS=8 \
  ARGON2_MEMORY_KIB=1024 ARGON2_ITERATIONS=1 AUTH_RATE_LIMIT=10000 EMAIL_BACKEND=console
"$BIN" migrate >/dev/null 2>&1
"$BIN" serve >"$LOG" 2>&1 &
BACKEND=$!
trap 'kill "$BACKEND" 2>/dev/null; wait "$BACKEND" 2>/dev/null || true' EXIT

for _ in $(seq 1 100); do
  curl -sf "http://127.0.0.1:$PORT/healthz" >/dev/null && break
  sleep 0.1
done

npx vite build --logLevel warn
API_TARGET="http://127.0.0.1:$PORT" BACKEND_LOG="$LOG" BACKEND_CMD="$BIN" npx playwright test "${@:3}"
