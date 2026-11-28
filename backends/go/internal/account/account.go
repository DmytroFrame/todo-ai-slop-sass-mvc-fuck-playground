// Package account implements /healthz, /api/v1/plans and /api/v1/me/*: profile,
// password, plan, personal API tokens and account deletion. JWT only: API tokens
// can't manage the account.
package account

import (
	"context"
	"strconv"
	"strings"

	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/app"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/plans"
	"taskly/backends/go/internal/security"
	"taskly/backends/go/internal/session"
	"taskly/backends/go/internal/users"
	"taskly/backends/go/internal/validate"
)

// Me is the Me object: the user, the plan and usage counts.
type Me struct {
	users.JSON
	Subscription *plans.Plan `json:"subscription"`
	Usage        Usage       `json:"usage"`
}

// Usage counts what the plan limits.
type Usage struct {
	Todos     int64 `json:"todos"`
	APITokens int64 `json:"api_tokens"`
	Sessions  int64 `json:"sessions"`
}

// Token is the API token object; Key is set only when it is created.
type Token struct {
	ID         int64   `json:"id"`
	Name       string  `json:"name"`
	Prefix     string  `json:"prefix"`
	CreatedAt  string  `json:"created_at"`
	LastUsedAt *string `json:"last_used_at"`
	Key        string  `json:"key,omitempty"`
}

func (t *Token) dest() []any { return []any{&t.ID, &t.Name, &t.Prefix, &t.CreatedAt, &t.LastUsedAt} }

const tokenColumns = "id, name, key_prefix, @TS(created_at) AS created_at, @TS(last_used_at) AS last_used_at"

// Service holds the account operations.
type Service struct{ c *app.Container }

func (s *Service) me(ctx context.Context, ex db.Executor, u *users.User) (*Me, error) {
	m := &Me{JSON: u.JSON(), Subscription: plans.Of(u.Plan)}
	err := ex.QueryRow(ctx,
		`SELECT (SELECT count(*) FROM todos WHERE owner_id = $1),
		        (SELECT count(*) FROM api_tokens WHERE user_id = $1),
		        (SELECT count(*) FROM sessions WHERE user_id = $1 AND `+session.Alive("")+`)`,
		u.ID).Scan(&m.Usage.Todos, &m.Usage.APITokens, &m.Usage.Sessions)
	return m, err
}

func (s *Service) update(ctx context.Context, sql string, args ...any) (*users.User, error) {
	u, err := users.One(s.c.DBs.Primary.QueryRow(ctx, sql+" RETURNING "+users.Columns, args...))
	if err == nil && u == nil {
		return nil, api.Unauthorized() // deleted meanwhile
	}
	return u, err
}

// checkPassword reads the hash, then verifies it with no connection held.
func (s *Service) checkPassword(ctx context.Context, u *users.User, password string) (bool, error) {
	hash, err := users.PasswordHash(ctx, s.c.DBs.Primary, u.ID)
	if err != nil || hash == "" {
		return false, err
	}
	return s.c.Passwords.Verify(ctx, password, hash).Valid, nil
}

// changePassword keeps the current session; the others end only when asked.
func (s *Service) changePassword(ctx context.Context, u *users.User, sessionID int64, current, next string, signOutOthers bool) (int64, error) {
	ok, err := s.checkPassword(ctx, u, current)
	if err != nil {
		return 0, err
	}
	if !ok {
		return 0, api.Field("current_password", "Incorrect password.")
	}
	if problem := validate.Password(next, u.Email); problem != "" {
		return 0, api.Field("new_password", problem)
	}
	hash := s.c.Passwords.Hash(ctx, next)
	var signedOut int64
	err = s.c.DBs.Primary.Tx(ctx, func(tx db.Tx) error {
		if _, err := tx.Exec(ctx, "UPDATE users SET password_hash = $2 WHERE id = $1", u.ID, hash); err != nil {
			return err
		}
		if signOutOthers {
			n, err := tx.Exec(ctx, "DELETE FROM sessions WHERE user_id = $1 AND id <> $2", u.ID, sessionID)
			signedOut = n
			return err
		}
		return nil
	})
	return signedOut, err
}

func (s *Service) tokens(ctx context.Context, u *users.User) ([]Token, error) {
	out := []Token{}
	err := s.c.DBs.Reader(ctx, u.ID).Query(ctx,
		"SELECT "+tokenColumns+" FROM api_tokens WHERE user_id = $1 ORDER BY created_at DESC, id DESC",
		[]any{u.ID}, func(row db.Scanner) error {
			var t Token
			if err := row.Scan(t.dest()...); err != nil {
				return err
			}
			out = append(out, t)
			return nil
		})
	return out, err
}

// createToken returns the raw key once; it is stored only as a hash.
func (s *Service) createToken(ctx context.Context, u *users.User, rawName string) (*Token, error) {
	name := strings.TrimSpace(rawName)
	if name == "" || validate.Len(name) > 100 {
		return nil, api.Field("name", "Name must be 1-100 characters.")
	}
	plan := plans.Of(u.Plan)
	key := security.RandomToken("tk_")
	t := &Token{Key: key}
	err := s.c.DBs.Primary.Tx(ctx, func(tx db.Tx) error {
		// Lock the user row so concurrent requests can't exceed the plan limit.
		var one, n int64
		if err := tx.QueryRow(ctx, "SELECT 1 FROM users WHERE id = $1 @FOR_UPDATE", u.ID).Scan(&one); err != nil {
			return err
		}
		if err := tx.QueryRow(ctx, "SELECT count(*) FROM api_tokens WHERE user_id = $1", u.ID).Scan(&n); err != nil {
			return err
		}
		if n >= int64(plan.MaxAPITokens) {
			return api.NewError(403, "Your "+plan.Name+" plan allows up to "+strconv.Itoa(plan.MaxAPITokens)+
				" API token(s). Upgrade for more.", "plan_limit_reached")
		}
		return tx.QueryRow(ctx,
			"INSERT INTO api_tokens (user_id, name, key_hash, key_prefix) VALUES ($1, $2, $3, $4) RETURNING "+tokenColumns,
			u.ID, name, security.SHA256Hex(key), key[:10]).Scan(t.dest()...)
	})
	if err != nil {
		return nil, err
	}
	return t, nil
}

// Routes of /healthz, /api/v1/plans and /api/v1/me.
func Routes(c *app.Container) []app.Route {
	s := &Service{c: c}
	primary := c.DBs.Primary

	meResponse := func(r *api.Req, ex db.Executor, u *users.User) error {
		m, err := s.me(r.Ctx(), ex, u)
		if err != nil {
			return err
		}
		return r.JSON(200, m)
	}

	return []app.Route{
		{Method: "GET", Path: "/healthz", Handler: func(r *api.Req) error {
			if err := primary.Ping(r.Ctx()); err != nil {
				c.Log.Warn("health check failed", "err", err)
				return r.JSON(503, map[string]string{"status": "degraded", "database": "unavailable"})
			}
			return r.JSON(200, map[string]string{"status": "ok", "database": "ok"})
		}},

		{Method: "GET", Path: "/api/v1/plans", Handler: func(r *api.Req) error {
			return r.JSON(200, map[string]any{"plans": plans.All})
		}},

		{Method: "GET", Path: "/api/v1/me", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			return meResponse(r, c.DBs.Reader(r.Ctx(), auth.User.ID), auth.User)
		}},

		{Method: "PATCH", Path: "/api/v1/me", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			body, err := r.Fields("full_name")
			if err != nil {
				return err
			}
			u := auth.User
			name, present, err := body.Str("full_name")
			if err != nil {
				return err
			}
			if present {
				if validate.Len(name) > 150 {
					return api.Field("full_name", "Ensure this field has at most 150 characters.")
				}
				if u, err = s.update(r.Ctx(), "UPDATE users SET full_name = $2 WHERE id = $1", u.ID, name); err != nil {
					return err
				}
			}
			return meResponse(r, primary, u)
		}},

		{Method: "DELETE", Path: "/api/v1/me", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			body, err := r.Fields("password")
			if err != nil {
				return err
			}
			password, err := body.RequiredStr("password")
			if err != nil {
				return err
			}
			ok, err := s.checkPassword(r.Ctx(), auth.User, password)
			if err != nil {
				return err
			}
			if !ok {
				return api.Field("password", "Incorrect password.")
			}
			if _, err := primary.Exec(r.Ctx(), "DELETE FROM users WHERE id = $1", auth.User.ID); err != nil {
				return err
			}
			r.AddCookie(c.Sessions.Cookie(""))
			return r.NoContent()
		}},

		{Method: "POST", Path: "/api/v1/me/password", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			body, err := r.Fields("current_password", "new_password", "sign_out_other_sessions")
			if err != nil {
				return err
			}
			current, err := body.RequiredStr("current_password")
			if err != nil {
				return err
			}
			next, err := body.RequiredStr("new_password")
			if err != nil {
				return err
			}
			signOut := false
			switch body.Kind("sign_out_other_sessions") {
			case api.Absent, api.Null:
			case api.Bool:
				signOut, _ = body.BoolValue("sign_out_other_sessions")
			default:
				return api.Field("sign_out_other_sessions", "Must be a boolean.")
			}
			n, err := s.changePassword(r.Ctx(), auth.User, auth.SessionID, current, next, signOut)
			if err != nil {
				return err
			}
			return r.JSON(200, map[string]int64{"signed_out_sessions": n})
		}},

		{Method: "PUT", Path: "/api/v1/me/plan", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			body, err := r.Fields("plan")
			if err != nil {
				return err
			}
			code, err := body.RequiredStr("plan")
			if err != nil {
				return err
			}
			if _, ok := plans.Find(code); !ok {
				return api.Field("plan", "Unknown plan.")
			}
			// A manual switch until a payment provider is wired in.
			u, err := s.update(r.Ctx(), "UPDATE users SET plan = $2 WHERE id = $1", auth.User.ID, code)
			if err != nil {
				return err
			}
			return meResponse(r, primary, u)
		}},

		{Method: "GET", Path: "/api/v1/me/tokens", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			list, err := s.tokens(r.Ctx(), auth.User)
			if err != nil {
				return err
			}
			return r.JSON(200, map[string]any{"results": list})
		}},

		{Method: "POST", Path: "/api/v1/me/tokens", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			body, err := r.Fields("name")
			if err != nil {
				return err
			}
			name, err := body.RequiredStr("name")
			if err != nil {
				return err
			}
			t, err := s.createToken(r.Ctx(), auth.User, name)
			if err != nil {
				return err
			}
			return r.JSON(201, t)
		}},

		{Method: "DELETE", Path: "/api/v1/me/tokens/:id", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			id, err := api.ParseID(r.Param("id"))
			if err != nil {
				return err
			}
			n, err := primary.Exec(r.Ctx(), "DELETE FROM api_tokens WHERE id = $1 AND user_id = $2", id, auth.User.ID)
			if err != nil {
				return err
			}
			if n != 1 {
				return api.NotFound()
			}
			return r.NoContent()
		}},
	}
}
