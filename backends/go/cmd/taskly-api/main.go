// Command taskly-api is the standard backend CLI (spec/README.md §7):
//
//	taskly-api migrate | serve | make-admin <email>
package main

import (
	"context"
	"errors"
	"fmt"
	"log/slog"
	"net"
	"os"
	"os/signal"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"time"

	"taskly/backends/go/internal/account"
	"taskly/backends/go/internal/admin"
	"taskly/backends/go/internal/app"
	"taskly/backends/go/internal/auth"
	"taskly/backends/go/internal/config"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/server"
	"taskly/backends/go/internal/sessions"
	"taskly/backends/go/internal/todos"
	"taskly/backends/go/internal/validate"
)

const shutdownGrace = 15 * time.Second

func main() { os.Exit(run(os.Args[1:])) }

func run(args []string) int {
	command := "serve"
	if len(args) > 0 {
		command = args[0]
	}
	if (command != "serve" && command != "migrate" && command != "make-admin") || (command == "make-admin" && len(args) < 2) {
		fmt.Fprintln(os.Stderr, "usage: taskly-api [serve | migrate | make-admin <email>]")
		return 2
	}
	cfg, err := config.Load(nil)
	if err != nil {
		var ce *config.Error
		if errors.As(err, &ce) {
			for _, p := range ce.Problems {
				fmt.Fprintln(os.Stderr, "config:", p)
			}
		}
		return 1
	}
	log := newLogger(cfg.LogLevel)
	ctx := context.Background()

	// Commands always talk to the primary; only `serve` reads from replicas.
	primary, err := db.Open(ctx, cfg.DatabaseURL, cfg.DBPoolSize)
	if err != nil {
		log.Error("cannot open the database", "err", err)
		return 1
	}
	var replica db.Database
	if command == "serve" && cfg.DatabaseReadURL != "" {
		if replica, err = db.Open(ctx, cfg.DatabaseReadURL, cfg.DBPoolSize); err != nil {
			primary.Close()
			log.Error("cannot open DATABASE_READ_URL", "err", err)
			return 1
		}
	}
	dbs := db.NewDatabases(primary, replica, cfg.ReadAfterWrite)
	defer dbs.Close()

	if command == "make-admin" {
		return makeAdmin(ctx, primary, args[1])
	}
	if err := migrate(ctx, log, primary); err != nil {
		log.Error("migrations failed", "err", err)
		return 1
	}
	if command == "migrate" {
		log.Info("migrations applied")
		return 0
	}
	if err := serve(cfg, log, dbs); err != nil {
		log.Error("server failed", "err", err)
		return 1
	}
	return 0
}

func newLogger(level string) *slog.Logger {
	l := slog.LevelInfo
	switch level {
	case "debug", "trace":
		l = slog.LevelDebug
	case "warn", "warning":
		l = slog.LevelWarn
	case "error", "fatal":
		l = slog.LevelError
	}
	return slog.New(slog.NewTextHandler(os.Stderr, &slog.HandlerOptions{Level: l}))
}

// specDir is TASKLY_SPEC_DIR, or the spec/ directory of the checkout this binary
// (or the working directory) is in: go:embed can't reach outside the module.
func specDir() string {
	if dir := os.Getenv("TASKLY_SPEC_DIR"); dir != "" {
		return dir
	}
	var starts []string
	if exe, err := os.Executable(); err == nil {
		if real, err := filepath.EvalSymlinks(exe); err == nil {
			exe = real
		}
		starts = append(starts, filepath.Dir(exe))
	}
	if wd, err := os.Getwd(); err == nil {
		starts = append(starts, wd)
	}
	for _, start := range starts {
		for dir := start; ; dir = filepath.Dir(dir) {
			candidate := filepath.Join(dir, "spec")
			if info, err := os.Stat(filepath.Join(candidate, "db", "migrations")); err == nil && info.IsDir() {
				return candidate
			}
			if filepath.Dir(dir) == dir {
				break
			}
		}
	}
	return "../../spec"
}

func migrate(ctx context.Context, log *slog.Logger, primary db.Database) error {
	migrations, err := db.LoadMigrations(specDir(), primary.Engine())
	if err != nil {
		return err
	}
	applied, err := db.Migrate(ctx, primary, migrations)
	for _, name := range applied {
		log.Info("applied migration " + name)
	}
	return err
}

func makeAdmin(ctx context.Context, primary db.Database, raw string) int {
	email := validate.NormalizeEmail(raw)
	n, err := primary.Exec(ctx, "UPDATE users SET is_admin = TRUE WHERE email = $1", email)
	if err != nil {
		fmt.Fprintln(os.Stderr, "make-admin:", err)
		return 1
	}
	if n != 1 {
		fmt.Fprintln(os.Stderr, "no user with email "+email)
		return 1
	}
	fmt.Println(email + " is now an admin")
	return 0
}

func routes(c *app.Container) []app.Route {
	var all []app.Route
	for _, module := range []func(*app.Container) []app.Route{
		account.Routes, auth.Routes, sessions.Routes, admin.Routes, todos.Routes,
	} {
		all = append(all, module(c)...)
	}
	return all
}

func serve(cfg *config.Config, log *slog.Logger, dbs *db.Databases) error {
	c := app.New(cfg, log, dbs)
	srv := server.New(c, routes(c))
	if cfg.Debug {
		log.Warn("DEBUG mode is on; do not use in production")
	}
	addr := net.JoinHostPort(strings.Trim(cfg.Host, "[]"), strconv.Itoa(cfg.Port))
	ln, err := net.Listen("tcp", addr)
	if err != nil {
		return err
	}
	log.Info("listening on " + ln.Addr().String())

	stop := make(chan os.Signal, 1)
	signal.Notify(stop, syscall.SIGTERM, syscall.SIGINT)
	failed := make(chan error, 1)
	go func() { failed <- srv.Serve(ln) }()

	select {
	case err := <-failed:
		return err
	case <-stop:
	}
	log.Info("shutting down, finishing in-flight requests")
	ctx, cancel := context.WithTimeout(context.Background(), shutdownGrace)
	defer cancel()
	if err := srv.Shutdown(ctx); err != nil {
		log.Warn("shutdown", "err", err)
	}
	c.Mailer.Drain()
	return nil
}
