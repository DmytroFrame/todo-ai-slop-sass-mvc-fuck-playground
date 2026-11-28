#!/usr/bin/env python3
"""Turn a results/<run> directory from run.py into report.md (+ summary.json).

    python3 loadtest/analyze.py loadtest/results/<run> [--ref s0400] [--slo-ms 500]
"""

import argparse
import json
import re
import statistics
from collections import defaultdict
from pathlib import Path

ENGINE_ORDER = ["postgres", "cluster", "sqlite"]
BACKEND_ORDER = ["c", "rust", "django", "bun"]
ORDER = [f"{b}-{e}" for e in ENGINE_ORDER for b in BACKEND_ORDER]
PARTS = ["db", "pool", "hash", "app", "outside"]
EXTRA = ["sql", "total", "queries"]


def load_config(path):
    meta = json.loads((path / "meta.json").read_text())
    k6 = json.loads((path / "k6.json").read_text())["metrics"] if (path / "k6.json").exists() else {}
    stats = defaultdict(list)  # container → [(t, cpu%, mem MiB, pids)]
    for line in (path / "docker_stats.tsv").read_text().splitlines() if (path / "docker_stats.tsv").exists() else []:
        t, raw = line.split("\t", 1)
        try:
            d = json.loads(raw)
        except json.JSONDecodeError:
            continue
        mem = d.get("MemUsage", "0B").split("/")[0].strip()
        stats[service(d["Name"])].append(
            (float(t), float(d["CPUPerc"].rstrip("%") or 0), to_mib(mem), int(d.get("PIDs") or 0)))
    waits = defaultdict(list)  # node → [(t, type, event, state, count)]
    for f in sorted(path.glob("pg_waits*.tsv")):
        node = f.stem.removeprefix("pg_waits_") if f.stem != "pg_waits" else "db"
        for line in f.read_text().splitlines():
            fields = line.split("\t", 1)[1].split("|")
            if len(fields) == 5 and fields[4].isdigit():
                waits[node].append((float(fields[0]), fields[1], fields[2], fields[3], int(fields[4])))
    statements = {}  # node → pg_stat_statements rows
    for f in sorted(path.glob("pg_statements*.json")):
        node = f.stem.removeprefix("pg_statements_") if f.stem != "pg_statements" else "db"
        statements[node] = json.loads(f.read_text() or "[]") or []
    log = (path / "k6.log").read_text() if (path / "k6.log").exists() else ""
    return {"meta": meta, "k6": k6, "stats": stats, "waits": waits, "statements": statements, "log": log}


def service(container):
    """taskly-load-db-replica-1-1 → db-replica-1; the first run's `postgres` was the primary."""
    name = re.sub(r"^taskly-load-|-\d+$", "", container)
    return "db" if name == "postgres" else name


def to_mib(text):
    m = re.match(r"([\d.]+)\s*([KMG]i?B|B)", text)
    if not m:
        return 0.0
    n, unit = float(m[1]), m[2]
    return n * {"B": 1 / 2**20, "KiB": 1 / 1024, "KB": 1 / 1024, "MiB": 1, "MB": 1, "GiB": 1024, "GB": 1024}[unit]


def windows(meta):
    """Scenario → (start, end) offsets in seconds, mirroring k6/taskly.js."""
    out, gap, s = {"warmup": (0, 20)}, 5, 20 + 5
    for vus in meta["steps"]:
        out[f"s{vus:04d}"] = (s, s + meta["step_seconds"])
        s += meta["step_seconds"] + gap
    s += 15 - gap  # SETTLE in k6/taskly.js
    out["max"] = (s, s + 45)
    s += 45 + gap
    out["login"] = (s, s + 30)
    return out


def metric(cfg, name, stat):
    m = cfg["k6"].get(name)
    return m["values"].get(stat) if m else None


def resources(cfg, scenario):
    start, end = windows(cfg["meta"])[scenario]
    t0 = cfg["meta"]["started"]
    out = {}
    for who, rows in cfg["stats"].items():
        sel = [r for r in rows if t0 + start + 5 <= r[0] <= t0 + end]
        if sel:
            out[who] = {"cpu_avg": statistics.mean(r[1] for r in sel), "cpu_max": max(r[1] for r in sel),
                        "mem_max": max(r[2] for r in sel), "pids_max": max(r[3] for r in sel)}
    # All PostgreSQL nodes together (the primary alone without replicas).
    nodes = [v for k, v in out.items() if k == "db" or k.startswith("db-replica")]
    if nodes:
        out["postgres"] = {"cpu_avg": sum(v["cpu_avg"] for v in nodes), "cpu_max": sum(v["cpu_max"] for v in nodes),
                           "mem_max": sum(v["mem_max"] for v in nodes), "pids_max": 0}
    return out


def step_row(cfg, sc):
    dur = lambda st: metric(cfg, f"http_req_duration{{kind:api,scenario:{sc}}}", st)
    count = metric(cfg, f"http_reqs{{kind:api,scenario:{sc}}}", "count") or 0
    seconds = windows(cfg["meta"])[sc][1] - windows(cfg["meta"])[sc][0]
    failed = metric(cfg, f"http_req_failed{{kind:api,scenario:{sc}}}", "rate")
    unexpected = metric(cfg, f"unexpected_responses{{scenario:{sc}}}", "count") or 0
    return {"rps": count / seconds, "count": count, "p50": dur("med"), "p95": dur("p(95)"), "p99": dur("p(99)"),
            "max": dur("max"), "failed": failed or 0.0, "unexpected": unexpected / count if count else 0.0,
            "parts": {p: metric(cfg, f"st_{p}{{scenario:{sc}}}", "avg") for p in PARTS + EXTRA},
            "parts_p95": {p: metric(cfg, f"st_{p}{{scenario:{sc}}}", "p(95)") for p in PARTS + ["total"]},
            "res": resources(cfg, sc)}


def fmt(v, digits=1, unit=""):
    if v is None:
        return "–"
    return f"{v:,.{digits}f}{unit}".replace(",", " ")


def table(headers, rows):
    lines = ["| " + " | ".join(headers) + " |", "|" + "|".join("---:" if i else "---" for i in range(len(headers))) + "|"]
    lines += ["| " + " | ".join(str(c) for c in row) + " |" for row in rows]
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("run", type=Path)
    ap.add_argument("--ref", default="s0400", help="step for the per-endpoint comparison")
    ap.add_argument("--slo-ms", type=float, default=500)
    args = ap.parse_args()

    configs = {p.name: load_config(p) for p in sorted(args.run.iterdir()) if (p / "meta.json").exists()}
    names = [n for n in ORDER if n in configs] + [n for n in configs if n not in ORDER]
    steps = [f"s{v:04d}" for v in next(iter(configs.values()))["meta"]["steps"]]
    summary, md = {}, []

    md.append(f"# Taskly load test — {args.run.name}\n")
    md.append(f"SLO for capacity: p95 < {args.slo_ms:.0f} ms and < 1 % failed/unexpected responses.\n")

    # ------------------------------------------------ capacity per step
    md.append("## 1. Steps of concurrent users (think time ≈1 s between actions)\n")
    rows = []
    for n in names:
        cfg = configs[n]
        summary[n] = {"steps": {}, "meta": cfg["meta"]}
        capacity = None
        for sc in steps:
            r = step_row(cfg, sc)
            summary[n]["steps"][sc] = r
            ok = r["p95"] is not None and r["p95"] < args.slo_ms and r["failed"] < 0.01 and r["unexpected"] < 0.01
            if ok and r["count"]:
                capacity = sc
            api, pg = r["res"].get("api", {}), r["res"].get("postgres", {})
            rows.append([n, int(sc[1:]), fmt(r["rps"], 0), fmt(r["p50"]), fmt(r["p95"]), fmt(r["p99"]),
                         fmt(r["failed"] * 100, 2), fmt(api.get("cpu_avg"), 0), fmt(api.get("mem_max"), 0),
                         fmt(pg.get("cpu_avg"), 0) if not n.endswith("sqlite") else "–", "✅" if ok else "❌"])
        summary[n]["capacity"] = capacity
    md.append(table(["config", "users", "req/s", "p50 ms", "p95 ms", "p99 ms", "failed %", "API CPU %", "API mem MiB",
                     "PG CPU %", "SLO"], rows))

    md.append("\n## 2. Capacity, peak throughput, password hashing\n")
    rows = []
    for n in names:
        cfg, s = configs[n], summary[n]
        cap = s["capacity"]
        mx, lg = step_row(cfg, "max"), step_row(cfg, "login")
        s["max"], s["login"] = mx, lg
        logins = (metric(cfg, "http_req_duration{name:auth.login,scenario:login}", "count") or 0) / 30
        s["logins_per_s"] = logins
        meta = cfg["meta"]
        rows.append([n, int(cap[1:]) if cap else "< " + steps[0][1:], fmt(s["steps"][cap]["rps"], 0) if cap else "–",
                     fmt(mx["rps"], 0), fmt(mx["p95"]), fmt(mx["res"].get("api", {}).get("cpu_avg"), 0),
                     fmt(logins, 0), fmt(lg["p95"]), fmt((meta.get("memory_peak_bytes") or 0) / 2**20, 0),
                     "yes" if meta.get("oom_killed") else "no", fmt((meta.get("db_size_bytes") or 0) / 2**20, 0)])
    md.append(table(["config", "max users in SLO", "req/s there", "peak req/s (64 VU, no think)", "peak p95 ms",
                     "peak API CPU %", "logins/s", "login p95 ms", "cgroup peak MiB (incl. page cache)", "OOM", "DB size MiB"], rows))

    # ------------------------------------------------ CPU cost
    md.append("\n## 3. Resource cost\n")
    rows = []
    for n in names:
        s = summary[n]
        for sc in (args.ref, "max"):
            r = s["steps"].get(sc) or s[sc]
            api, pg = r["res"].get("api", {}), r["res"].get("postgres", {})
            cpu = api.get("cpu_avg")
            per_k = cpu / 100 * 1000 / r["rps"] if cpu and r["rps"] else None
            pg_k = pg.get("cpu_avg") / 100 * 1000 / r["rps"] if pg.get("cpu_avg") and r["rps"] and not n.endswith("sqlite") else None
            rows.append([n, sc, fmt(r["rps"], 0), fmt(cpu, 0), fmt(per_k, 2), fmt(pg_k, 2), fmt(api.get("mem_max"), 0),
                         api.get("pids_max", "–")])
    md.append(table(["config", "scenario", "req/s", "API CPU %", "API CPU-s / 1000 req", "PG CPU-s / 1000 req",
                     "API mem MiB", "threads/PIDs"], rows))

    # ------------------------------------------------ where time goes per step
    md.append("\n## 4. Where request time goes, by load (Server-Timing, mean ms per request)\n")
    md.append("`outside` = k6 duration − server total: accept queue, waiting for a worker/thread, network. "
              "`pool` = waiting for a DB connection (C only; Rust counts it inside `db`, Django has none). "
              "`hash` includes waiting for a HASH_CONCURRENCY slot. `(sql)` = Rust on PostgreSQL only: statement "
              "execution as sqlx reports it, inside `db`.\n")
    rows = []
    for n in names:
        for sc in steps + ["max", "login"]:
            r = summary[n]["steps"].get(sc) or summary[n][sc]
            p = r["parts"]
            rows.append([n, sc, fmt(p["total"], 2), fmt(p["db"], 2), fmt(p["sql"], 2), fmt(p["pool"], 2), fmt(p["hash"], 2),
                         fmt(p["app"], 2), fmt(p["outside"], 2), fmt(p["queries"], 1), fmt(r["p95"])])
    md.append(table(["config", "scenario", "server total", "db", "(sql)", "pool", "hash", "app", "outside", "queries/req",
                     "p95 client"], rows))

    # ------------------------------------------------ per endpoint at ref step
    md.append(f"\n## 5. Endpoints at {args.ref} (p95 ms, client side)\n")
    endpoint_names = sorted({k.split("name:")[1].split(",")[0] for cfg in configs.values() for k in cfg["k6"]
                             if k.startswith("http_req_duration{name:") and f"scenario:{args.ref}" in k
                             and cfg["k6"][k]["values"].get("count")})
    rows = []
    for e in endpoint_names:
        row = [e]
        for n in names:
            row.append(fmt(metric(configs[n], f"http_req_duration{{name:{e},scenario:{args.ref}}}", "p(95)")))
        row.append(fmt(metric(configs[names[0]], f"http_req_duration{{name:{e},scenario:{args.ref}}}", "count"), 0))
        rows.append(row)
    md.append(table(["endpoint"] + names + ["count (" + names[0] + ")"], rows))

    md.append(f"\n### Breakdown per endpoint at {args.ref} (mean ms: db / pool / hash / app / outside, queries)\n")
    for n in names:
        rows = []
        for e in endpoint_names:
            vals = [metric(configs[n], f"st_{p}{{name:{e},scenario:{args.ref}}}", "avg") for p in PARTS]
            q = metric(configs[n], f"st_queries{{name:{e},scenario:{args.ref}}}", "avg")
            if any(v is not None for v in vals):
                rows.append([e] + [fmt(v, 2) for v in vals] + [fmt(q, 1)])
        rows.sort(key=lambda r: -sum(float(x.replace(" ", "")) for x in r[1:6] if x != "–"))
        md.append(f"\n**{n}**\n")
        md.append(table(["endpoint", "db", "pool", "hash", "app", "outside", "queries"], rows[:14]))

    # ------------------------------------------------ PostgreSQL
    for n in names:
        cfg = configs[n]
        if not cfg["statements"]:
            continue
        nodes = sorted(cfg["statements"])
        if len(nodes) > 1:
            md.append(f"\n## PostgreSQL: {n} — work per node (pg_stat_statements, top 40 per node)\n")
            rows = []
            for node in nodes:
                st = cfg["statements"][node]
                res = resources(cfg, "max").get(node, {})
                rows.append([node, sum(x["calls"] for x in st), fmt(sum(x["total_exec_time"] for x in st) / 1000, 1),
                             fmt(sum((x.get("wal_bytes") or 0) for x in st) / 2**20, 1), fmt(res.get("cpu_avg"), 0)])
            md.append(table(["node", "calls", "exec s", "WAL MiB", "CPU % at max"], rows))
        primary = cfg["statements"].get("db", [])
        md.append(f"\n## PostgreSQL: {n} — top statements by total time (primary)\n")
        total = sum(s["total_exec_time"] for s in primary) or 1
        rows = [[f"`{s['query'][:110].replace('|', '/')}`", s["calls"], fmt(s["total_exec_time"] / 1000, 1),
                 fmt(s["total_exec_time"] / total * 100, 1), fmt(s["mean_exec_time"], 3), fmt(s["max_exec_time"], 1),
                 fmt(100 * s["shared_blks_hit"] / max(1, s["shared_blks_hit"] + s["shared_blks_read"]), 1)]
                for s in primary[:12]]
        md.append(table(["query", "calls", "total s", "% of top-40", "mean ms", "max ms", "cache hit %"], rows))
        for node, waits in sorted(cfg["waits"].items()):
            agg = defaultdict(int)
            samples = len({w[0] for w in waits}) or 1
            for _, typ, ev, state, cnt in waits:
                agg[(typ, ev, state)] += cnt
            md.append(f"\nActive backends on {node} by wait event (mean over {samples} samples, all scenarios):\n")
            md.append(table(["wait type", "event", "state", "avg active"],
                            [[t, e, s, fmt(c / samples, 2)] for (t, e, s), c in sorted(agg.items(), key=lambda x: -x[1])[:8]]))

    # ------------------------------------------------ errors
    md.append("\n## Unexpected responses (first lines of the k6 log)\n")
    for n in names:
        lines = [l for l in configs[n]["log"].splitlines() if "unexpected" in l or "level=error" in l]
        kinds = defaultdict(int)
        for l in lines:
            m = re.search(r"unexpected (\d+) (\S+)", l)
            kinds[f"{m[1]} {m[2]}" if m else l[:80]] += 1
        md.append(f"- **{n}**: " + (", ".join(f"{k} ×{v}" for k, v in sorted(kinds.items(), key=lambda x: -x[1])[:8]) or "none"))

    (args.run / "report.md").write_text("\n".join(md) + "\n")
    (args.run / "summary.json").write_text(json.dumps(summary, indent=1, default=str))
    print(f"wrote {args.run / 'report.md'}")


if __name__ == "__main__":
    main()
