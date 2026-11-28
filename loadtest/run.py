#!/usr/bin/env python3
"""Run the load test against every backend on PostgreSQL and SQLite.

    docker compose build api-c api-rust api-django     # from the repository root
    python3 loadtest/run.py                            # every backend × postgres, cluster, sqlite
    python3 loadtest/run.py rust:sqlite c:postgres     # some of them
    python3 loadtest/analyze.py loadtest/results/<run>

For each configuration: fresh database → `taskly-api migrate` → seed.py → start the
backend (2 CPUs, 1 GiB) → k6 (k6/taskly.js, on the host) while sampling
`docker stats` and, on PostgreSQL, pg_stat_activity → collect pg_stat_statements,
database size, peak memory and logs into results/<run>/<backend>-<engine>/.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
COMPOSE = ["docker", "compose", "-f", str(HERE / "docker-compose.yml")]
PROJECT = "taskly-load"
BASE_URL = "http://localhost:18080"
MAILPIT = "http://localhost:18025"
PG_DB = "taskly_load"

# Each backend configured the way its server model wants 2 CPUs, all with 16 DB connections.
BACKENDS = {
    "c": {
        "image": "py-shit-api-c",
        "cli": "taskly-api",
        # Event loop + handler threads: idle keep-alive connections need no thread.
        "env": {"WORKERS": "32"},
    },
    "rust": {"image": "py-shit-api-rust", "cli": "taskly-api", "env": {"WORKERS": "2"}},  # tokio threads = CPUs
    "django": {"image": "py-shit-api-django", "cli": "bin/taskly-api", "env": {"PROCESSES": "2", "WORKERS": "8"}},
    # One event loop per process: two processes on one port, 8 connections each.
    # One process; goroutines on GOMAXPROCS=2 threads (Go also reads the cgroup limit).
    "go": {"image": "py-shit-api-go", "cli": "taskly-api", "env": {"WORKERS": "16", "GOMAXPROCS": "2"}},
    "bun": {"image": "py-shit-api-bun", "cli": "bin/taskly-api", "env": {"PROCESSES": "2", "WORKERS": "8"}},
    # The same TypeScript code on Express: Bun (node:http compat, node:cluster) and Node (reusePort).
    "bun-express": {"image": "py-shit-api-bun", "cli": "bin/taskly-api-bun-express", "env": {"PROCESSES": "2", "WORKERS": "8"}},
    "node-express": {"image": "py-shit-api-node-express", "cli": "bin/taskly-api-node-express", "env": {"PROCESSES": "2", "WORKERS": "8"}},
}
# postgres: the primary directly (the first run's topology); cluster: PgBouncer with
# writes to the primary and reads from three replicas; sqlite: a file in the container.
ENGINES = {
    "postgres": {"DATABASE_URL": f"postgresql://taskly:taskly@db:5432/{PG_DB}"},
    "cluster": {
        "DATABASE_URL": f"postgresql://taskly:taskly@pgbouncer:6432/{PG_DB}",
        "DATABASE_READ_URL": f"postgresql://taskly:taskly@pgbouncer:6432/{PG_DB}_ro",
    },
    "sqlite": {"DATABASE_URL": "sqlite:////data/taskly.sqlite3"},
}
PG_NODES = ["db", "db-replica-1", "db-replica-2", "db-replica-3"]

WAITS_SQL = (
    "SELECT extract(epoch from now())::float8, coalesce(wait_event_type,'CPU'), coalesce(wait_event,'running'), "
    f"state, count(*) FROM pg_stat_activity WHERE datname = '{PG_DB}' AND pid <> pg_backend_pid() "
    "AND state <> 'idle' GROUP BY 2, 3, 4"
)
STATEMENTS_SQL = """
SELECT json_agg(t) FROM (
  SELECT regexp_replace(query, '\\s+', ' ', 'g') AS query, calls, total_exec_time, mean_exec_time,
         max_exec_time, rows, shared_blks_hit, shared_blks_read, wal_bytes
  FROM pg_stat_statements JOIN pg_database d ON d.oid = dbid
  WHERE d.datname = '%s' ORDER BY total_exec_time DESC LIMIT 40) t
""" % PG_DB


def log(msg):
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def sh(cmd, env=None, input=None, check=True, capture=True):
    res = subprocess.run(
        cmd, env={**os.environ, **(env or {})}, input=input, text=True,
        stdout=subprocess.PIPE if capture else None, stderr=subprocess.PIPE if capture else None,
    )
    if check and res.returncode != 0:
        raise SystemExit(f"command failed ({res.returncode}): {' '.join(cmd)}\n{res.stdout or ''}{res.stderr or ''}")
    return res.stdout or ""


def psql(sql, db="taskly", input=None, node="db"):
    # compose interpolates the whole file: give it the variables it expects.
    cmd = COMPOSE + ["exec", "-T", node, "psql", "-q", "-At", "-v", "ON_ERROR_STOP=1", "-U", "taskly", "-d", db]
    if sql:
        cmd += ["-c", sql]
    return sh(cmd, input=input, env=compose_env("rust", "postgres"))


def compose_env(backend, engine):
    b = BACKENDS[backend]
    return {
        "API_IMAGE": b["image"],
        "API_COMMAND": f"{b['cli']} serve",
        "DATABASE_READ_URL": "",
        **ENGINES[engine],
        "WORKERS": "16",
        "PROCESSES": "1",
        **b["env"],
    }


def wait_http(url, timeout=120):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with urllib.request.urlopen(url, timeout=2) as r:
                if r.status == 200:
                    return
        except Exception:
            pass
        time.sleep(0.5)
    raise SystemExit(f"{url} did not come up")


class Sampler(threading.Thread):
    """Streams lines of a long-running command into a file, each prefixed with a timestamp."""

    def __init__(self, cmd, path, input=None):
        super().__init__(daemon=True)
        self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE if input else subprocess.DEVNULL,
                                     stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        if input:
            self.proc.stdin.write(input)
            self.proc.stdin.flush()
        self.path = path

    def run(self):
        with open(self.path, "w") as out:
            for line in self.proc.stdout:
                line = re.sub(r"\x1b\[[0-9;]*[A-Za-z]", "", line).strip()
                if line:
                    out.write(f"{time.time():.3f}\t{line}\n")

    def stop(self):
        self.proc.terminate()
        try:
            self.proc.wait(5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        self.join(5)


def container(service):
    return f"{PROJECT}-{service}-1"


def prepare_database(backend, engine, env, users):
    sh(COMPOSE + ["rm", "-sf", "api"], env=env)
    if engine != "sqlite":
        psql(f"DROP DATABASE IF EXISTS {PG_DB} WITH (FORCE)")
        psql(f"CREATE DATABASE {PG_DB}")
        psql("CREATE EXTENSION IF NOT EXISTS pg_stat_statements", db=PG_DB)
    else:
        sh(COMPOSE + ["run", "--rm", "--no-deps", "-u", "0", "--entrypoint", "sh", "api",
                      "-c", "rm -f /data/taskly.sqlite3*; chmod 777 /data"], env=env)
    log("migrate")
    sh(COMPOSE + ["run", "--rm", "--no-deps", "api"] + BACKENDS[backend]["cli"].split() + ["migrate"], env=env)
    log(f"seed {users} users")
    seed = sh([sys.executable, str(HERE / "seed.py"), "--users", str(users)])
    if engine != "sqlite":
        psql(None, db=PG_DB, input=seed)
        psql("VACUUM ANALYZE", db=PG_DB)
        wait_for_replicas()
    else:
        script = (
            "import sqlite3,sys; c=sqlite3.connect('/data/taskly.sqlite3'); c.executescript(sys.stdin.read()); "
            "c.execute('ANALYZE'); c.execute('PRAGMA wal_checkpoint(TRUNCATE)'); c.close()"
        )
        sh(["docker", "run", "--rm", "-i", "-u", "0", "-v", f"{PROJECT}_sqlite:/data", "--entrypoint", "python",
            BACKENDS["django"]["image"], "-c", script], input=seed)
        sh(["docker", "run", "--rm", "-u", "0", "-v", f"{PROJECT}_sqlite:/data", "--entrypoint", "sh",
            BACKENDS["django"]["image"], "-c", "chmod 666 /data/*"])


def wait_for_replicas(timeout=120):
    """Replicas have replayed everything the primary wrote (seed included)."""
    target = psql("SELECT pg_current_wal_lsn()").strip()
    deadline = time.time() + timeout
    for node in PG_NODES[1:]:
        while psql(f"SELECT pg_last_wal_replay_lsn() >= '{target}'::pg_lsn", node=node).strip() != "t":
            if time.time() > deadline:
                raise SystemExit(f"{node} did not catch up")
            time.sleep(0.5)


def run_config(backend, engine, out, args):
    out.mkdir(parents=True, exist_ok=True)
    env = compose_env(backend, engine)
    log(f"=== {backend} on {engine}")
    prepare_database(backend, engine, env, args.users)
    sh(COMPOSE + ["up", "-d", "--no-deps", "api"], env=env)
    wait_http(f"{BASE_URL}/healthz")
    sh(["curl", "-s", "-X", "DELETE", f"{MAILPIT}/api/v1/messages"], check=False)
    pg = engine != "sqlite"
    if pg:
        for node in PG_NODES:
            psql("SELECT pg_stat_statements_reset()", db=PG_DB, node=node)

    watched = [container("api"), container("pgbouncer")] + [container(n) for n in PG_NODES]
    samplers = [Sampler(["docker", "stats", "--format", "{{json .}}", *watched], out / "docker_stats.tsv")]
    for node in PG_NODES if pg else []:
        cmd = COMPOSE + ["exec", "-T", node, "psql", "-At", "-F", "|", "-U", "taskly", "-d", PG_DB]
        samplers.append(Sampler(cmd, out / f"pg_waits_{node}.tsv", input=f"{WAITS_SQL} \\watch 0.5\n"))
    for s in samplers:
        s.start()

    started = time.time()
    k6_env = {"BASE_URL": BASE_URL, "MAILPIT": MAILPIT, "OUT": str(out / "k6.json"), "USERS": str(args.users),
              "STEPS": args.steps, "STEP_SECONDS": str(args.step_seconds), "K6_NO_USAGE_REPORT": "true"}
    log(f"k6 (steps {args.steps})")
    with open(out / "k6.log", "w") as k6log:
        cmd = f"ulimit -n 65536; exec k6 run --quiet {HERE / 'k6' / 'taskly.js'}"
        res = subprocess.run(["bash", "-c", cmd], env={**os.environ, **k6_env}, stdout=k6log, stderr=subprocess.STDOUT)
    finished = time.time()
    for s in samplers:
        s.stop()
    for line in (out / "k6.log").read_text().splitlines():
        if line.startswith(("s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "max", "login")):
            print("    " + line, flush=True)

    meta = {"backend": backend, "engine": engine, "started": started, "finished": finished, "k6_exit": res.returncode,
            "steps": [int(x) for x in args.steps.split(",")], "step_seconds": args.step_seconds,
            "env": {k: v for k, v in env.items() if k in ("WORKERS", "PROCESSES")}}
    inspect = json.loads(sh(["docker", "inspect", container("api")]))[0]
    meta["oom_killed"] = inspect["State"]["OOMKilled"]
    meta["restarts"] = inspect["RestartCount"]
    meta["running"] = inspect["State"]["Running"]
    peak = sh(["docker", "exec", container("api"), "cat", "/sys/fs/cgroup/memory.peak"], check=False).strip()
    meta["memory_peak_bytes"] = int(peak) if peak.isdigit() else None
    meta["threads"] = sh(["docker", "exec", container("api"), "sh", "-c",
                          "cat /sys/fs/cgroup/pids.peak 2>/dev/null || echo"], check=False).strip()
    if pg:
        meta["db_size_bytes"] = int(psql(f"SELECT pg_database_size('{PG_DB}')"))
        for node in PG_NODES:
            statements = psql(STATEMENTS_SQL, db=PG_DB, node=node).strip()
            (out / f"pg_statements_{node}.json").write_text(statements or "[]")
        meta["replication_lag"] = psql(
            "SELECT json_agg(json_build_object('replica', application_name, 'replay_lag_ms', "
            "extract(epoch from replay_lag) * 1000)) FROM pg_stat_replication").strip()
        meta["pg_counts"] = psql(
            "SELECT json_build_object('users', (SELECT count(*) FROM users), 'todos', (SELECT count(*) FROM todos), "
            "'sessions', (SELECT count(*) FROM sessions))", db=PG_DB).strip()
    else:
        size = sh(["docker", "exec", container("api"), "sh", "-c", "du -cb /data/taskly.sqlite3* | tail -1"], check=False)
        meta["db_size_bytes"] = int(size.split()[0]) if size.split() and size.split()[0].isdigit() else None
        meta["sqlite_files"] = sh(["docker", "exec", container("api"), "ls", "-l", "/data"], check=False)
    (out / "api.log").write_text(sh(COMPOSE + ["logs", "--no-color", "api"], env=env, check=False))
    (out / "meta.json").write_text(json.dumps(meta, indent=2))
    sh(COMPOSE + ["rm", "-sf", "api"], env=env)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("configs", nargs="*", help="backend:engine, e.g. rust:sqlite (default: all)")
    parser.add_argument("--users", type=int, default=6500)
    parser.add_argument("--steps", default="200,400,800,1600,3200,6400")
    parser.add_argument("--step-seconds", type=int, default=40)
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    if not shutil.which("k6"):
        raise SystemExit("k6 is not installed (brew install k6)")
    configs = [tuple(c.split(":")) for c in args.configs] or [(b, e) for e in ENGINES for b in BACKENDS]
    for backend, engine in configs:
        if backend not in BACKENDS or engine not in ENGINES:
            raise SystemExit(f"unknown configuration {backend}:{engine}")
    out = args.out or HERE / "results" / time.strftime("%Y%m%d-%H%M%S")
    log(f"results in {out}")
    sh(COMPOSE + ["up", "-d", "--wait", *PG_NODES, "mailpit"], env=compose_env("rust", "postgres"))
    sh(COMPOSE + ["up", "-d", "pgbouncer"], env=compose_env("rust", "postgres"))
    for backend, engine in configs:
        run_config(backend, engine, out / f"{backend}-{engine}", args)
    log("done; analyze with: python3 loadtest/analyze.py " + str(out))


if __name__ == "__main__":
    main()
