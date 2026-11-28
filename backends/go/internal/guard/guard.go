// Package guard authenticates requests (spec/README.md §1). A JWT is valid only
// while its session exists; personal API tokens (tk_…) work on /todos only.
// Lookups always use the primary: ending a session or deleting a token revokes it
// at once, which a lagging replica can't promise. The modules' own reads may use a
// replica (db.Databases.Reader).
package guard

import (
	"strings"
	"time"

	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/config"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/security"
	"taskly/backends/go/internal/session"
	"taskly/backends/go/internal/users"
)

// SessionAuth is a user signed in with an access token.
type SessionAuth struct {
	User      *users.User
	SessionID int64
}

// Authenticator checks credentials.
type Authenticator struct {
	dbs *db.Databases
	cfg *config.Config
}

// New returns an authenticator.
func New(dbs *db.Databases, cfg *config.Config) *Authenticator {
	return &Authenticator{dbs: dbs, cfg: cfg}
}

var sessionUserSQL = "SELECT " + users.QualifiedColumns + " FROM sessions s JOIN users u ON u.id = s.user_id " +
	"WHERE s.id = $1 AND s.user_id = $2 AND " + session.Alive("s.")

const tokenUserSQL = "SELECT " + users.QualifiedColumns +
	", (t.last_used_at IS NULL OR t.last_used_at < @AGO('60 seconds')) AS stale " +
	"FROM api_tokens t JOIN users u ON u.id = t.user_id WHERE t.key_hash = $1"

// Session authenticates account, session and admin endpoints: a JWT whose session is alive.
func (a *Authenticator) Session(r *api.Req) (*SessionAuth, error) {
	token := bearer(r.Header("Authorization"))
	if token == "" || strings.HasPrefix(token, "tk_") {
		return nil, api.Unauthorized()
	}
	auth, err := a.fromJWT(r, token)
	if err != nil {
		return nil, err
	}
	if auth == nil || !auth.User.IsActive {
		return nil, api.Unauthorized()
	}
	a.noteRequest(r, auth.User)
	return auth, nil
}

// Admin is Session for an administrator.
func (a *Authenticator) Admin(r *api.Req) (*SessionAuth, error) {
	auth, err := a.Session(r)
	if err != nil {
		return nil, err
	}
	if !auth.User.IsAdmin {
		return nil, api.NewError(403, "Administrator access required.", "admin_required")
	}
	return auth, nil
}

// Verified authenticates todo endpoints: a JWT or a personal API token, and a confirmed email.
func (a *Authenticator) Verified(r *api.Req) (*users.User, error) {
	token := bearer(r.Header("Authorization"))
	var user *users.User
	switch {
	case token == "":
	case strings.HasPrefix(token, "tk_"):
		u, err := a.fromAPIToken(r, token)
		if err != nil {
			return nil, err
		}
		user = u
	default:
		auth, err := a.fromJWT(r, token)
		if err != nil {
			return nil, err
		}
		if auth != nil {
			user = auth.User
		}
	}
	if user == nil || !user.IsActive {
		return nil, api.Unauthorized()
	}
	if !user.EmailVerified {
		return nil, api.NewError(403, "Confirm your email address first.", "email_not_verified")
	}
	a.noteRequest(r, user)
	return user, nil
}

func (a *Authenticator) fromJWT(r *api.Req, token string) (*SessionAuth, error) {
	claims, ok := security.VerifyAccessToken(token, a.cfg.JWTSecret, time.Now().Unix())
	if !ok {
		return nil, nil
	}
	u, err := users.One(a.dbs.Primary.QueryRow(r.Ctx(), sessionUserSQL, claims.SessionID, claims.UserID))
	if err != nil || u == nil {
		return nil, err
	}
	return &SessionAuth{User: u, SessionID: claims.SessionID}, nil
}

func (a *Authenticator) fromAPIToken(r *api.Req, token string) (*users.User, error) {
	hash := security.SHA256Hex(token)
	u := &users.User{}
	var stale bool
	err := a.dbs.Primary.QueryRow(r.Ctx(), tokenUserSQL, hash).Scan(append(u.Dest(), &stale)...)
	if err == db.ErrNoRows {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	// last_used_at is kept to the minute: one write per token per minute, not per request.
	if stale {
		if _, err := a.dbs.Primary.Exec(r.Ctx(), "UPDATE api_tokens SET last_used_at = @NOW WHERE key_hash = $1", hash); err != nil {
			return nil, err
		}
	}
	return u, nil
}

// noteRequest: a writing request sends this user's reads to the primary for a moment.
func (a *Authenticator) noteRequest(r *api.Req, u *users.User) {
	if !r.State.Reading.Load() {
		a.dbs.NoteWrite(u.ID)
	}
}

func bearer(value string) string {
	scheme, token, ok := strings.Cut(value, " ")
	if !ok || !strings.EqualFold(scheme, "bearer") {
		return ""
	}
	return strings.TrimSpace(token)
}
