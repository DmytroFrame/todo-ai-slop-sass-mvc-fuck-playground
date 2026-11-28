# Load test

Virtual users that behave like real ones, against every backend (C, Rust, Django,
Bun) in three database topologies, with the same resources: the backend container
gets **2 CPUs and 1 GiB**. k6 runs on the host.

| Engine | Topology |
|---|---|
| `postgres` | the primary directly (2 CPUs, 2 GiB) |
| `cluster` | PgBouncer (transaction pooling) → writes and authentication on the primary, other GET reads on three streaming replicas (1 CPU, 1 GiB each) |
| `sqlite` | a file in the backend's container |

```bash
brew install k6                                     # or the grafana/k6 image
docker compose build api-c api-rust api-django api-bun   # repository root
python3 loadtest/run.py                             # ≈ 85 min for all 12 configurations
python3 loadtest/run.py rust:sqlite --steps 100,400 # a subset, shorter
python3 loadtest/analyze.py loadtest/results/<run>  # → report.md, summary.json
```

## What runs

| File | Role |
|---|---|
| `docker-compose.yml` | PostgreSQL 19 primary + 3 replicas (pg_stat_statements everywhere), PgBouncer, Mailpit (SMTP sink), the backend under test |
| `seed.py` | 6500 verified users (more than the largest step), ~160k tasks, API tokens, 3 sessions each (SQL for both engines) |
| `k6/taskly.js` | personas and scenarios, Server-Timing → k6 metrics |
| `run.py` | per configuration: fresh DB → migrate → seed → start → k6 + samplers → collect |
| `analyze.py` | tables: capacity, resources, time breakdown, endpoints, top SQL, waits |

**Personas** (virtual user *n* plays seeded user *n*): browser users (≈78 %) that read,
add, edit, complete, search and delete tasks, refresh their access token
(`ACCESS_TOKEN_TTL=60`), sometimes sign out and in again or change profile, plan or
password; new users (5 %) that sign up, open the verification email, reset the
password by email and log in (emails read from Mailpit); scripts (15 %) on a
personal API token; admins (2 %) browsing users and sessions.

**Scenarios**: warmup, then 40 s steps of 200 → 6400 concurrent users with think
time; `max` — 64 users with no think time (peak throughput of the task API);
`login` — 32 users logging in and out (Argon2 throughput).

**Backend settings**: each server model gets what it needs for 2 CPUs, all with
16 database connections and `HASH_CONCURRENCY=4`:

| Backend | Settings | Why |
|---|---|---|
| C | `WORKERS=1024`, `DB_POOL_SIZE=16` | one thread per keep-alive connection |
| Rust | `WORKERS=2`, `DB_POOL_SIZE=16` | tokio worker threads = CPUs |
| Django | `PROCESSES=2`, `WORKERS=8` | gunicorn gthread, one process per CPU (GIL) |
| Bun | `PROCESSES=2`, `WORKERS=8` | one event loop per process, `reusePort` |

**Measurements**: k6 latency per endpoint and step; the backend's `Server-Timing`
(db, pool, hash, app; *outside* = client time − server time, i.e. queueing and
network); `docker stats` once a second; on PostgreSQL `pg_stat_activity` wait
events twice a second and `pg_stat_statements` at the end.
