package server_test

import (
	"context"
	"encoding/json"
	"io"
	"log/slog"
	"path/filepath"
	"regexp"
	"strings"
	"testing"

	"github.com/valyala/fasthttp"

	"taskly/backends/go/internal/account"
	"taskly/backends/go/internal/admin"
	"taskly/backends/go/internal/app"
	"taskly/backends/go/internal/auth"
	"taskly/backends/go/internal/config"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/server"
	"taskly/backends/go/internal/sessions"
	"taskly/backends/go/internal/todos"
)

// newServer serves a fresh SQLite database, migrated from the repository's spec/.
func newServer(t *testing.T) fasthttp.RequestHandler {
	t.Helper()
	env := map[string]string{
		"DEBUG": "1", "JWT_SECRET": "test-secret-0123456789abcdef-0123456789", "SERVER_TIMING": "1",
		"ARGON2_MEMORY_KIB": "1024", "ARGON2_ITERATIONS": "1", "CORS_ALLOW_ORIGIN": "https://app.example",
		"DATABASE_URL": "sqlite:///" + filepath.Join(t.TempDir(), "taskly.db"),
	}
	cfg, err := config.Load(func(k string) string { return env[k] })
	if err != nil {
		t.Fatal(err)
	}
	ctx := context.Background()
	primary, err := db.Open(ctx, cfg.DatabaseURL, 4)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(primary.Close)
	migrations, err := db.LoadMigrations(filepath.Join("..", "..", "..", "..", "spec"), db.SQLite)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := db.Migrate(ctx, primary, migrations); err != nil {
		t.Fatal(err)
	}
	if applied, err := db.Migrate(ctx, primary, migrations); err != nil || len(applied) != 0 {
		t.Fatalf("second run applied %v, %v", applied, err)
	}
	c := app.New(cfg, slog.New(slog.NewTextHandler(io.Discard, nil)), db.NewDatabases(primary, nil, 0))
	var routes []app.Route
	for _, m := range []func(*app.Container) []app.Route{account.Routes, auth.Routes, sessions.Routes, admin.Routes, todos.Routes} {
		routes = append(routes, m(c)...)
	}
	return server.New(c, routes).Handler()
}

type response struct {
	status int
	header *fasthttp.ResponseHeader
	body   map[string]any
	raw    []byte
}

func do(h fasthttp.RequestHandler, method, path, body string, headers ...string) response {
	var ctx fasthttp.RequestCtx
	ctx.Request.Header.SetMethod(method)
	ctx.Request.SetRequestURI(path)
	if body != "" {
		ctx.Request.Header.SetContentType("application/json")
		ctx.Request.SetBodyString(body)
	}
	for i := 0; i+1 < len(headers); i += 2 {
		ctx.Request.Header.Set(headers[i], headers[i+1])
	}
	h(&ctx)
	r := response{status: ctx.Response.StatusCode(), header: &ctx.Response.Header, raw: ctx.Response.Body()}
	_ = json.Unmarshal(r.raw, &r.body)
	return r
}

func TestHTTPRules(t *testing.T) {
	h := newServer(t)

	r := do(h, "GET", "/nope", "")
	if r.status != 404 || r.body["error"] != "Not found." {
		t.Fatalf("404: %d %s", r.status, r.raw)
	}
	r = do(h, "PUT", "/api/v1/todos", "")
	if r.status != 405 || string(r.header.Peek("Allow")) != "GET, HEAD, POST" {
		t.Fatalf("405: %d Allow=%q", r.status, r.header.Peek("Allow"))
	}
	r = do(h, "GET", "/api/v1/plans/", "")
	if r.status != 200 || string(r.header.Peek("X-Content-Type-Options")) != "nosniff" ||
		string(r.header.Peek("Cache-Control")) != "no-store" {
		t.Fatalf("plans/: %d %s", r.status, r.raw)
	}
	timing := regexp.MustCompile(`^db;dur=[\d.]+;desc="\d+ queries", pool;dur=[\d.]+, hash;dur=[\d.]+, app;dur=[\d.]+, total;dur=[\d.]+$`)
	if st := string(r.header.Peek("Server-Timing")); !timing.MatchString(st) {
		t.Fatalf("Server-Timing %q", st)
	}
	r = do(h, "OPTIONS", "/api/v1/todos", "", "Origin", "https://app.example", "Access-Control-Request-Method", "POST")
	if r.status != 204 || string(r.header.Peek("Access-Control-Allow-Origin")) != "https://app.example" {
		t.Fatalf("preflight: %d", r.status)
	}
	r = do(h, "GET", "/api/v1/todos/clear-completed", "")
	if r.status != 405 || string(r.header.Peek("Allow")) != "POST" {
		t.Fatalf("literal routes first: %d %q", r.status, r.header.Peek("Allow"))
	}
	r = do(h, "GET", "/api/v1/me", "")
	if r.status != 401 || string(r.header.Peek("WWW-Authenticate")) != "Bearer" {
		t.Fatalf("401: %d", r.status)
	}
}

func TestSignupFlow(t *testing.T) {
	h := newServer(t)
	r := do(h, "POST", "/api/v1/auth/signup", `{"email":"Go@Example.com","password":"Sup3r-secret-pass"}`, "User-Agent", "go-test")
	if r.status != 201 {
		t.Fatalf("signup: %d %s", r.status, r.raw)
	}
	cookie := string(r.header.PeekCookie("taskly_refresh"))
	if !strings.HasPrefix(cookie, "taskly_refresh=rt_") || !strings.Contains(cookie, "Max-Age=31536000") ||
		!strings.Contains(cookie, "Path=/api/v1/auth/refresh") {
		t.Fatalf("cookie %q", cookie)
	}
	token := r.body["access_token"].(string)
	r = do(h, "GET", "/api/v1/me", "", "Authorization", "Bearer "+token)
	if r.status != 200 || r.body["email"] != "go@example.com" {
		t.Fatalf("me: %d %s", r.status, r.raw)
	}
	r = do(h, "GET", "/api/v1/todos", "", "Authorization", "Bearer "+token)
	if r.status != 403 || r.body["code"] != "email_not_verified" {
		t.Fatalf("unverified: %d %s", r.status, r.raw)
	}
	refresh := strings.TrimPrefix(strings.SplitN(cookie, ";", 2)[0], "taskly_refresh=")
	r = do(h, "POST", "/api/v1/auth/refresh", "", "X-Requested-With", "t", "Cookie", "taskly_refresh="+refresh)
	if r.status != 200 {
		t.Fatalf("refresh: %d %s", r.status, r.raw)
	}
	// The old token is now the previous one: presenting it again ends the session.
	r = do(h, "POST", "/api/v1/auth/refresh", "", "X-Requested-With", "t", "Cookie", "taskly_refresh="+refresh)
	if r.status != 401 || !strings.Contains(string(r.header.PeekCookie("taskly_refresh")), "Max-Age=0") {
		t.Fatalf("replay: %d", r.status)
	}
	if r = do(h, "GET", "/api/v1/me", "", "Authorization", "Bearer "+token); r.status != 401 {
		t.Fatalf("session should be gone: %d", r.status)
	}
}
