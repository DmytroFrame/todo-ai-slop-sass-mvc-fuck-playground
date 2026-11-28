// Package app is the composition root: it builds every service once and hands the
// modules what they need. Modules depend on these, not on each other's internals,
// so a service can be replaced (a shared rate limiter, another mailer) in one place.
package app

import (
	"log/slog"
	"os"

	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/config"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/guard"
	"taskly/backends/go/internal/mail"
	"taskly/backends/go/internal/ratelimit"
	"taskly/backends/go/internal/security"
	"taskly/backends/go/internal/session"
)

// Container holds the services.
type Container struct {
	Config    *config.Config
	Log       *slog.Logger
	DBs       *db.Databases
	Passwords *security.Hasher
	Sessions  *session.Service
	Auth      *guard.Authenticator
	Mailer    mail.Mailer
	Limiter   *ratelimit.Limiter
}

// New wires the services.
func New(cfg *config.Config, log *slog.Logger, dbs *db.Databases) *Container {
	return &Container{
		Config:    cfg,
		Log:       log,
		DBs:       dbs,
		Passwords: security.NewHasher(cfg.Argon2, cfg.HashConcurrency),
		Sessions:  session.NewService(cfg),
		Auth:      guard.New(dbs, cfg),
		Mailer:    mail.New(cfg, os.Stderr, log),
		Limiter:   ratelimit.New(),
	}
}

// Route is one endpoint of a module.
type Route struct {
	Method  string
	Path    string // Fiber syntax: /api/v1/todos/:id
	Handler api.Handler
}
