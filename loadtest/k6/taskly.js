// Taskly load test: virtual users that behave like real ones, in rising steps.
//
//   k6 run -e BASE_URL=http://localhost:18080 -e MAILPIT=http://localhost:18025 \
//          -e OUT=results/x/k6.json loadtest/k6/taskly.js
//
// Virtual user n plays user n of seed.py, by persona (n % 100):
//   browser (≈78%)  signed-in web app user: reads, adds, edits, completes, searches and
//                   deletes tasks; refreshes the access token (ACCESS_TOKEN_TTL=60);
//                   sometimes signs out and back in, changes profile, plan or password
//   signup  (5%)    new user: signup → email verification link → password reset by
//                   email → login → first tasks (emails read from Mailpit)
//   script  (15%)   automation with a personal API token (tk_…) on /todos
//   admin   (2%)    browses users and sessions
//
// Scenarios (closed model, think time between actions): warmup, then steps of
// 200…6400 concurrent users, then "max" (64 users with no think time: peak
// throughput of the task API) and "login" (32 users logging in: Argon2 throughput).
//
// Every request is tagged name=<endpoint>; the Server-Timing header is split into
// st_db / st_pool / st_hash / st_app / st_total, and st_outside is the time spent
// outside the handler (accept queue, worker wait, network).

import http from "k6/http";
import { check, sleep } from "k6";
import { Counter, Trend } from "k6/metrics";
import crypto from "k6/crypto";
import encoding from "k6/encoding";

const BASE = __ENV.BASE_URL || "http://localhost:18080";
const API = `${BASE}/api/v1`;
const MAILPIT = __ENV.MAILPIT || "http://localhost:18025";
const PASSWORD = "Load-test-pass-2026";
const ALT_PASSWORD = "Load-test-pass-2027";
const THINK = Number(__ENV.THINK || 1);
const STEPS = (__ENV.STEPS || "200,400,800,1600,3200,6400").split(",").map(Number);
const STEP_SECONDS = Number(__ENV.STEP_SECONDS || 40);
const GAP = 5;
// Seeded users (seed.py --users): must exceed the largest step.
const USERS = Number(__ENV.USERS || 6500);
// Before "max": longer than the servers' 10 s keep-alive timeout, so connections left
// by the last step are gone.
const SETTLE = 15;

const NAMES = [
  "auth.login", "auth.refresh", "auth.signup", "auth.verify", "auth.reset_request",
  "auth.reset_confirm", "me.get", "me.patch", "me.plan", "me.password", "plans.list",
  "sessions.list", "sessions.logout", "todos.list", "todos.filter", "todos.search",
  "todos.create", "todos.get", "todos.update", "todos.toggle", "todos.delete",
  "todos.clear", "tokens.list", "admin.users", "admin.sessions", "admin.user_sessions",
  "script.list", "script.create", "script.update", "script.delete",
];
const PARTS = ["db", "sql", "pool", "queue", "hash", "app", "total", "outside", "queries"];
const st = Object.fromEntries(PARTS.map((p) => [p, new Trend(`st_${p}`, p !== "queries")]));
const unexpected = new Counter("unexpected_responses");

// ------------------------------------------------------------------ scenarios

const scenarios = {
  warmup: { executor: "constant-vus", vus: 50, duration: "20s", startTime: "0s", gracefulStop: "3s" },
};
let start = 20 + GAP;
const stepNames = [];
for (const vus of STEPS) {
  const name = `s${String(vus).padStart(4, "0")}`;
  stepNames.push(name);
  scenarios[name] = { executor: "constant-vus", vus, duration: `${STEP_SECONDS}s`, startTime: `${start}s`, gracefulStop: "3s" };
  start += STEP_SECONDS + GAP;
}
start += SETTLE - GAP;
scenarios.max = { executor: "constant-vus", vus: 64, duration: "45s", startTime: `${start}s`, gracefulStop: "3s", exec: "maxThroughput" };
start += 45 + GAP;
scenarios.login = { executor: "constant-vus", vus: 32, duration: "30s", startTime: `${start}s`, gracefulStop: "3s", exec: "loginOnly" };

// Thresholds only to make k6 keep these sub-metrics for handleSummary.
const thresholds = {};
const keep = (metric, rule = "max>=0") => (thresholds[metric] = [rule]);
for (const sc of [...stepNames, "warmup", "max", "login"]) {
  keep(`http_req_duration{kind:api,scenario:${sc}}`);
  keep(`http_reqs{kind:api,scenario:${sc}}`, "count>=0");
  keep(`http_req_failed{kind:api,scenario:${sc}}`, "rate>=0");
  keep(`unexpected_responses{scenario:${sc}}`, "count>=0");
  for (const p of PARTS) keep(`st_${p}{scenario:${sc}}`);
  for (const n of NAMES) {
    keep(`http_req_duration{name:${n},scenario:${sc}}`);
    for (const p of PARTS) keep(`st_${p}{name:${n},scenario:${sc}}`);
  }
}
thresholds["http_req_failed{kind:api}"] = ["rate>=0"];

export const options = {
  scenarios,
  thresholds,
  noCookiesReset: true, // the refresh cookie survives between iterations, like a browser
  summaryTrendStats: ["avg", "min", "med", "p(90)", "p(95)", "p(99)", "max", "count"],
  discardResponseBodies: false,
  insecureSkipTLSVerify: true,
  userAgent: "k6-taskly-loadtest",
};

// ------------------------------------------------------------------ helpers

const b64url = (bytes) => encoding.b64encode(bytes, "rawurl");
const refreshToken = (n) => "rt_" + b64url(crypto.sha256(`load-refresh-${n}`, "binary"));
const apiToken = (n) => "tk_" + b64url(crypto.sha256(`load-api-${n}`, "binary"));
const rand = (a, b) => a + Math.random() * (b - a);
const pick = (xs) => xs[Math.floor(Math.random() * xs.length)];
const think = (a = 0.5, b = 2) => THINK && sleep(rand(a, b) * THINK);
const WORDS = "invoice report deploy review call email draft budget plan release fix test design meeting".split(" ");

let warned = 0;

function record(res, name) {
  const header = res.headers["Server-Timing"];
  if (header) {
    const parts = {};
    for (const m of header.matchAll(/(\w+);dur=([\d.]+)(?:;desc="(\d+) queries")?/g)) {
      parts[m[1]] = Number(m[2]);
      if (m[3] !== undefined) parts.queries = Number(m[3]);
    }
    const tags = { name };
    for (const p of ["db", "sql", "pool", "queue", "hash", "app", "total", "queries"]) {
      if (parts[p] !== undefined) st[p].add(parts[p], tags);
    }
    if (parts.total !== undefined) st.outside.add(Math.max(0, res.timings.duration - parts.total), tags);
  }
}

function call(state, method, path, name, body, extra = {}) {
  const headers = { "X-Forwarded-For": state.ip, ...extra.headers };
  if (body !== undefined) headers["Content-Type"] = "application/json";
  if (extra.auth !== false && state.bearer) headers.Authorization = `Bearer ${state.bearer}`;
  const res = http.request(method, API + path, body === undefined ? null : JSON.stringify(body), {
    headers,
    tags: { name, kind: "api" },
    timeout: "20s",
    responseCallback: http.expectedStatuses(...(extra.ok || [{ min: 200, max: 299 }])),
  });
  record(res, name);
  const ok = (extra.ok || [{ min: 200, max: 299 }]).some((s) => (typeof s === "number" ? res.status === s : res.status >= s.min && res.status <= s.max));
  if (!ok) {
    unexpected.add(1, { name, status: String(res.status) });
    if (warned++ < 3) console.warn(`unexpected ${res.status} ${name} ${method} ${path}: ${String(res.body).slice(0, 160)}`);
  }
  return res;
}

const json = (res) => {
  try {
    return res.json();
  } catch (_) {
    return null;
  }
};

function newState(n) {
  return {
    n,
    ip: `10.${(n >> 16) & 255}.${(n >> 8) & 255}.${n & 255}`,
    email: `u${n}@load.test`,
    password: PASSWORD,
    bearer: null,
    issuedAt: 0,
    todoIds: [],
    seeded: false,
  };
}

function jar(token) {
  http.cookieJar().set(BASE, "taskly_refresh", token, { path: "/api/v1/auth/refresh" });
}

function refresh(s) {
  const res = call(s, "POST", "/auth/refresh", "auth.refresh", undefined, {
    auth: false,
    headers: { "X-Requested-With": "fetch" },
    ok: [{ min: 200, max: 299 }, 401],
  });
  const body = res.status === 200 ? json(res) : null;
  if (body && body.access_token) {
    s.bearer = body.access_token;
    s.issuedAt = Date.now();
    return true;
  }
  s.bearer = null;
  return false;
}

function login(s) {
  const res = call(s, "POST", "/auth/login", "auth.login", { email: s.email, password: s.password }, { auth: false });
  const body = json(res);
  if (res.status === 200 && body) {
    s.bearer = body.access_token;
    s.issuedAt = Date.now();
    return true;
  }
  return false;
}

// Signed in with a fresh access token, like the web app does before a call.
function ensureSession(s) {
  if (!s.seeded) {
    s.seeded = true;
    jar(refreshToken(s.n)); // the seeded session of this user
  }
  if (s.bearer && Date.now() - s.issuedAt < 45000) return true;
  return refresh(s) || login(s);
}

function loadTodos(s, name = "todos.list", query = "") {
  const res = call(s, "GET", `/todos?limit=50${query}`, name);
  const body = json(res);
  if (body && body.results) s.todoIds = body.results.map((t) => t.id);
  return body;
}

function newTodo() {
  const todo = { title: `${pick(WORDS)} ${pick(WORDS)} ${Math.floor(Math.random() * 1e6)}`, priority: pick(["low", "medium", "high"]) };
  if (Math.random() < 0.5) todo.notes = Array.from({ length: Math.floor(rand(3, 40)) }, () => pick(WORDS)).join(" ");
  if (Math.random() < 0.4) todo.due_date = `2026-12-${String(Math.floor(rand(1, 29))).padStart(2, "0")}`;
  return todo;
}

// ------------------------------------------------------------------ personas

function browserVisit(s) {
  if (!ensureSession(s)) return think(2, 4);
  if (s.fresh !== false) {
    s.fresh = false;
    call(s, "GET", "/me", "me.get");
  }
  const page = loadTodos(s);
  think();

  // Keep free users clear of the 50-task limit.
  if (page && page.count > 42) {
    call(s, "POST", "/todos/clear-completed", "todos.clear");
    loadTodos(s);
    think();
  }

  for (let i = 0, k = Math.floor(rand(1, 3)); i < k; i++) {
    const res = call(s, "POST", "/todos", "todos.create", newTodo(), { ok: [201, 403] });
    const body = json(res);
    if (body && body.id) s.todoIds.unshift(body.id);
    think();
  }
  if (s.todoIds.length) {
    const id = pick(s.todoIds);
    call(s, "GET", `/todos/${id}`, "todos.get", undefined, { ok: [200, 404] });
    think(0.3, 1);
    call(s, "PATCH", `/todos/${id}`, "todos.update", { title: `edited ${pick(WORDS)} ${id}`, notes: pick(WORDS) }, { ok: [200, 404] });
    think();
  }
  if (s.todoIds.length > 1) {
    call(s, "PATCH", `/todos/${pick(s.todoIds)}`, "todos.toggle", { is_done: Math.random() < 0.7 }, { ok: [200, 404] });
    think();
  }
  if (Math.random() < 0.5) {
    loadTodos(s, "todos.filter", `&status=${pick(["active", "done", "overdue"])}`);
    think();
  }
  if (Math.random() < 0.35) {
    call(s, "GET", `/todos?q=${pick(WORDS)}&limit=20`, "todos.search");
    think();
  }
  if (s.todoIds.length > 5 && Math.random() < 0.6) {
    const id = s.todoIds.pop();
    call(s, "DELETE", `/todos/${id}`, "todos.delete", undefined, { ok: [204, 404] });
    think();
  }

  const r = Math.random();
  if (r < 0.1) {
    call(s, "GET", "/sessions", "sessions.list");
  } else if (r < 0.15) {
    call(s, "GET", "/plans", "plans.list", undefined, { auth: false });
    call(s, "PUT", "/me/plan", "me.plan", { plan: pick(["free", "pro"]) }, { ok: [200, 403] });
  } else if (r < 0.19) {
    call(s, "PATCH", "/me", "me.patch", { full_name: `Load User ${s.n} ${pick(WORDS)}` });
  } else if (r < 0.22) {
    call(s, "GET", "/me/tokens", "tokens.list");
  } else if (r < 0.25) {
    // New device: sign out here, sign in again (Argon2) on the next visit.
    call(s, "DELETE", "/sessions/current", "sessions.logout", undefined, { ok: [204] });
    s.bearer = null;
    http.cookieJar().clear(BASE);
    login(s);
  } else if (r < 0.255) {
    const next = s.password === PASSWORD ? ALT_PASSWORD : PASSWORD;
    const res = call(s, "POST", "/me/password", "me.password", { current_password: s.password, new_password: next });
    if (res.status === 200) s.password = next;
  }
  think(2, 5); // between visits
}

function readLink(email, kind) {
  for (let i = 0; i < 20; i++) {
    const res = http.get(`${MAILPIT}/api/v1/search?query=${encodeURIComponent(`to:${email} subject:${kind}`)}&limit=1`, {
      tags: { name: "mailpit", kind: "ext" },
    });
    const list = json(res);
    if (list && list.messages && list.messages.length) {
      const msg = json(http.get(`${MAILPIT}/api/v1/message/${list.messages[0].ID}`, { tags: { name: "mailpit", kind: "ext" } }));
      const m = msg && /token=([A-Za-z0-9_-]+)/.exec(msg.Text || "");
      if (m) return m[1];
    }
    sleep(0.25);
  }
  return null;
}

function signupJourney(s) {
  const email = `new-${s.n}-${__ITER}-${Date.now()}@load.test`;
  const u = { ...newState(s.n), email, password: PASSWORD, seeded: true };
  http.cookieJar().clear(BASE);
  call(u, "GET", "/plans", "plans.list", undefined, { auth: false });
  think(2, 5); // filling the form
  const res = call(u, "POST", "/auth/signup", "auth.signup", { email, password: PASSWORD, full_name: "New Load User" }, { auth: false });
  const body = json(res);
  if (res.status !== 201 || !body) return think(2, 4);
  u.bearer = body.access_token;
  u.issuedAt = Date.now();

  think(3, 8); // opening the inbox
  const verify = readLink(email, "Confirm");
  if (verify) call(u, "POST", "/auth/verify-email", "auth.verify", { token: verify }, { auth: false });
  think();
  for (let i = 0; i < 3; i++) {
    call(u, "POST", "/todos", "todos.create", newTodo(), { ok: [201] });
    think();
  }
  loadTodos(u);
  think(3, 6);

  // Forgot the password on another device.
  call(u, "POST", "/auth/password-reset", "auth.reset_request", { email }, { auth: false, ok: [202] });
  think(3, 8);
  const reset = readLink(email, "Reset");
  if (reset) {
    call(u, "POST", "/auth/password-reset/confirm", "auth.reset_confirm", { token: reset, new_password: ALT_PASSWORD }, { auth: false });
    think();
    u.password = ALT_PASSWORD;
    login(u);
    loadTodos(u);
  }
  think(3, 6);
}

function scriptRun(s) {
  const t = { ...s, bearer: apiToken(s.n) };
  const page = json(call(t, "GET", "/todos?status=active&limit=100", "script.list"));
  think(0.2, 0.8);
  const created = [];
  for (let i = 0, k = Math.floor(rand(1, 4)); i < k; i++) {
    const body = json(call(t, "POST", "/todos", "script.create", { ...newTodo(), title: `sync ${s.n}-${__ITER}-${i}` }, { ok: [201, 403] }));
    if (body && body.id) created.push(body.id);
    think(0.1, 0.4);
  }
  if (page && page.results && page.results.length) {
    const todo = pick(page.results);
    call(t, "PATCH", `/todos/${todo.id}`, "script.update", { priority: pick(["low", "medium", "high"]) }, { ok: [200, 404] });
    think(0.1, 0.4);
  }
  for (const id of created) {
    call(t, "DELETE", `/todos/${id}`, "script.delete", undefined, { ok: [204, 404] });
    think(0.1, 0.4);
  }
  think(2, 6); // cron interval
}

function adminVisit(s) {
  if (!ensureSession(s)) return think(2, 4);
  const users = json(call(s, "GET", `/admin/users?q=${encodeURIComponent(`u${Math.floor(rand(1, 400))}`)}&limit=20`, "admin.users"));
  think(1, 3);
  if (users && users.results && users.results.length) {
    call(s, "GET", `/admin/sessions?user_id=${pick(users.results).id}`, "admin.user_sessions");
    think(1, 3);
  }
  call(s, "GET", `/admin/sessions?limit=50&offset=${Math.floor(rand(0, 2000))}`, "admin.sessions");
  think(3, 6);
}

// ------------------------------------------------------------------ entry points

let me = null;

export default function () {
  me = me || newState(__VU);
  const slot = __VU % 100;
  if (slot === 92 || slot === 93) return adminVisit(me);
  if (slot >= 75 && slot < 90) return scriptRun(me);
  if (slot >= 70 && slot < 75) return signupJourney(me);
  return browserVisit(me);
}

// Task API at full speed: signed-in users, no think time.
export function maxThroughput() {
  me = me || newState(__VU);
  if (!ensureSession(me)) return;
  loadTodos(me);
  const body = json(call(me, "POST", "/todos", "todos.create", newTodo(), { ok: [201, 403] }));
  if (body && body.id) {
    call(me, "PATCH", `/todos/${body.id}`, "todos.toggle", { is_done: true });
    call(me, "DELETE", `/todos/${body.id}`, "todos.delete", undefined, { ok: [204] });
  }
  call(me, "GET", "/todos?status=active&limit=20", "todos.filter");
}

// Password hashing throughput: login and sign the new session out again.
export function loginOnly() {
  const s = newState(USERS - __VU); // above every step's VU ids: untouched passwords
  if (login(s)) call(s, "DELETE", "/sessions/current", "sessions.logout", undefined, { ok: [204] });
}

export function handleSummary(data) {
  const out = {};
  if (__ENV.OUT) out[__ENV.OUT] = JSON.stringify(data);
  const pct = (m) => (m ? `${m.values["p(95)"].toFixed(1)}ms` : "-");
  const lines = [...stepNames, "max", "login"].map((sc) => {
    const d = data.metrics[`http_req_duration{kind:api,scenario:${sc}}`];
    const r = data.metrics[`http_reqs{kind:api,scenario:${sc}}`];
    const f = data.metrics[`http_req_failed{kind:api,scenario:${sc}}`];
    const seconds = sc === "max" ? 45 : sc === "login" ? 30 : STEP_SECONDS;
    return `${sc.padEnd(6)} rps=${r ? (r.values.count / seconds).toFixed(0) : "-"} p95=${pct(d)} failed=${f ? (f.values.rate * 100).toFixed(2) : "-"}%`;
  });
  out.stdout = lines.join("\n") + "\n";
  return out;
}
