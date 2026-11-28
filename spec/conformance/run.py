#!/usr/bin/env python3
"""
Run the conformance suites against one or more backends.

    python3 spec/conformance/run.py c rust django
    python3 spec/conformance/run.py django --db sqlite
    python3 spec/conformance/run.py ./path/to/other-backend --protocol

BACKEND is a known name (c, rust, go, django, bun, bun-express, node-express) or the path of any executable that
implements the CLI from spec/README.md §7 (`migrate`, `serve`, `make-admin`).

For each backend: recreate the scratch database, `migrate`, `serve`, run
test_api.py, stop it (SIGTERM must exit 0). With several backends, also start them
all on one database and run test_interop.py.

--db is a PostgreSQL URL whose database name ends in "_test" (it is dropped and
recreated; default $TASKLY_TEST_DATABASE_URL or
postgresql://localhost:5432/taskly_conformance_test), or "sqlite" for a temporary
SQLite file. PostgreSQL needs `psql` on PATH.
"""

import argparse
import os
import signal
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
KNOWN = {
    "c": ROOT / "backends/c/build/taskly-api",
    "rust": ROOT / "backends/rust/target/release/taskly-api",
    "django": ROOT / "backends/django/bin/taskly-api",
    "bun": ROOT / "backends/typescript/bin/taskly-api",
    "bun-express": ROOT / "backends/typescript/bin/taskly-api-bun-express",
    "node-express": ROOT / "backends/typescript/bin/taskly-api-node-express",
    "go": ROOT / "backends/go/bin/taskly-api",
}
# Backends that speak HTTP themselves (not behind an application server).
# Bun's server (1.4.3) answers nothing to pipelined requests when the first one is
# handled asynchronously (backends/typescript/README.md): it belongs behind a proxy, like Django.
SERVES_HTTP_DIRECTLY = {"c", "rust", "go", "bun-express", "node-express"}

BACKEND_ENV = {
    "DEBUG": "1",
    "HOST": "127.0.0.1",
    "JWT_SECRET": "conformance-secret-0123456789abcdef-0123",
    "EMAIL_BACKEND": "console",
    "AUTH_RATE_LIMIT": "30",
    "TRUST_PROXY": "1",
    "COOKIE_SECURE": "0",
    "ARGON2_MEMORY_KIB": "1024",  # cheap hashing keeps the suite fast; formats are unchanged
    "ARGON2_ITERATIONS": "1",
    "ARGON2_PARALLELISM": "1",
    "WORKERS": "8",
    "APP_URL": "http://localhost:3000",
    "MAX_BODY_BYTES": "1048576",
}


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def reset_database(db):
    """Return a fresh DATABASE_URL."""
    if db == "sqlite":
        path = Path(tempfile.mkdtemp(prefix="taskly-conformance-")) / "taskly.sqlite3"
        return f"sqlite:///{path}"
    server, _, name = db.rpartition("/")
    if not name.endswith("_test"):
        sys.exit("--db: the PostgreSQL database name must end in _test (it is dropped and recreated)")
    for statement in (f'DROP DATABASE IF EXISTS "{name}" WITH (FORCE)', f'CREATE DATABASE "{name}"'):
        subprocess.run(["psql", f"{server}/postgres", "-X", "-q", "-c", statement], check=True)
    return db


class Backend:
    def __init__(self, name, executable, db_url, serve_url=None, read_url=None):
        self.name = name
        self.executable = str(executable)
        self.port = free_port()
        self.url = f"http://127.0.0.1:{self.port}"
        self.log = tempfile.NamedTemporaryFile(prefix=f"taskly-{Path(name).name}-", suffix=".log", delete=False).name
        self.env = {**os.environ, **BACKEND_ENV, "DATABASE_URL": serve_url or db_url, "PORT": str(self.port)}
        self.db_url = db_url  # direct, for the tests' own checks
        if read_url:
            self.env["DATABASE_READ_URL"] = read_url
        self.process = None

    def migrate(self):
        result = subprocess.run([self.executable, "migrate"], env=self.env, capture_output=True, text=True)
        if result.returncode != 0:
            sys.exit(f"{self.name}: migrate failed\n{result.stdout}{result.stderr}")

    def start(self):
        with open(self.log, "w") as log:
            self.process = subprocess.Popen([self.executable, "serve"], env=self.env, stdout=log, stderr=log)
        deadline = time.time() + 30
        while time.time() < deadline:
            if self.process.poll() is not None:
                sys.exit(f"{self.name}: exited during startup; see {self.log}")
            try:
                with urllib.request.urlopen(self.url + "/healthz", timeout=1) as r:
                    if r.status == 200:
                        return
            except OSError:
                time.sleep(0.1)
        sys.exit(f"{self.name}: did not become healthy; see {self.log}")

    def stop(self):
        """SIGTERM must shut the backend down cleanly (exit code 0)."""
        if not self.process or self.process.poll() is not None:
            return self.process.returncode if self.process else 0
        self.process.send_signal(signal.SIGTERM)
        try:
            return self.process.wait(timeout=20)
        except subprocess.TimeoutExpired:
            self.process.kill()
            return -9


def run_suite(module, env, extra):
    cmd = [sys.executable, "-m", "unittest", module, *extra]
    return subprocess.run(cmd, cwd=HERE, env=env).returncode == 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("backends", nargs="+", help="c, rust, go, django, bun, bun-express, node-express, or a path to an executable")
    parser.add_argument("--db", default=os.environ.get(
        "TASKLY_TEST_DATABASE_URL", "postgresql://localhost:5432/taskly_conformance_test"))
    parser.add_argument("--backend-db", help="DATABASE_URL for the backends when not --db (e.g. through PgBouncer)")
    parser.add_argument("--read-db", help="DATABASE_READ_URL for the backends (PostgreSQL replicas)")
    parser.add_argument("--protocol", action="store_true", help="also run raw-HTTP checks for path backends")
    parser.add_argument("--no-interop", action="store_true")
    parser.add_argument("-k", dest="pattern", help="only run tests matching this pattern")
    args = parser.parse_args()

    extra = ["-k", args.pattern] if args.pattern else []
    results = {}
    specs = []
    for name in args.backends:
        executable = KNOWN.get(name, Path(name))
        if not Path(executable).exists():
            sys.exit(f"{name}: {executable} not found (build it first, see its README)")
        specs.append((name, executable))

    for name, executable in specs:
        print(f"\n=== {name}: API conformance", flush=True)
        backend = Backend(name, executable, reset_database(args.db), args.backend_db, args.read_db)
        backend.migrate()
        backend.start()
        protocol = name in SERVES_HTTP_DIRECTLY or args.protocol
        env = {**backend.env, "TASKLY_BASE_URL": backend.url, "TASKLY_LOG": backend.log,
               "TASKLY_DB": backend.db_url, "TASKLY_CMD": backend.executable,
               "TASKLY_PROTOCOL": "1" if protocol else "0"}
        try:
            ok = run_suite("test_api", env, extra)
        finally:
            code = backend.stop()
        if code != 0:
            print(f"{name}: exit code {code} after SIGTERM (expected 0); log: {backend.log}")
            ok = False
        results[name] = ok

    if len(specs) > 1 and not args.no_interop:
        print(f"\n=== interop: {', '.join(n for n, _ in specs)} on one database", flush=True)
        db_url = reset_database(args.db)
        backends = [Backend(name, exe, db_url, args.backend_db, args.read_db) for name, exe in specs]
        backends[0].migrate()
        for b in backends:
            b.start()
        env = {**backends[0].env,
               "TASKLY_BACKENDS": ",".join(f"{b.name}={b.url}={b.log}" for b in backends),
               "TASKLY_DB": db_url}
        try:
            results["interop"] = run_suite("test_interop", env, extra)
        finally:
            for b in backends:
                b.stop()

    print("\n" + "\n".join(f"{'PASS' if ok else 'FAIL'}  {name}" for name, ok in results.items()))
    sys.exit(0 if all(results.values()) else 1)


if __name__ == "__main__":
    main()
