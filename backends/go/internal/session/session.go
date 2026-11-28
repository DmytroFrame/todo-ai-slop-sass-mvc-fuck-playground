// Package session implements sessions (spec/README.md §1): one row per signed-in
// device. The refresh token travels only in an httpOnly SameSite=Strict cookie
// scoped to the refresh endpoint.
package session

import (
	"context"
	"strconv"
	"strings"
	"time"

	"taskly/backends/go/internal/config"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/security"
	"taskly/backends/go/internal/users"
)

const (
	CookieName   = "taskly_refresh"
	cookiePath   = "/api/v1/auth/refresh"
	cookieMaxAge = 365 * 24 * 3600
)

// Alive is the SQL condition "session still alive" for a column prefix ("" or "s.").
func Alive(prefix string) string { return prefix + "last_used_at > @AGO('365 days')" }

// Columns of the Session object, for sessions aliased s; scanned by (*Row).Dest.
const Columns = "s.id, @TS(s.created_at) AS created_at, @TS(s.last_used_at) AS last_used_at, " +
	"@TS(@PLUS(s.last_used_at, '365 days')) AS expires_at, s.user_agent, s.ip"

// Row is the public Session object without `current` (spec/api/openapi.yaml).
type Row struct {
	ID         int64  `json:"id"`
	CreatedAt  string `json:"created_at"`
	LastUsedAt string `json:"last_used_at"`
	ExpiresAt  string `json:"expires_at"`
	UserAgent  string `json:"user_agent"`
	IP         string `json:"ip"`
}

// Dest are the scan destinations for Columns.
func (r *Row) Dest() []any {
	return []any{&r.ID, &r.CreatedAt, &r.LastUsedAt, &r.ExpiresAt, &r.UserAgent, &r.IP}
}

// Client is where a request comes from.
type Client struct {
	IP        string
	UserAgent string
}

// Service issues access tokens and refresh cookies.
type Service struct {
	cfg *config.Config
}

// NewService returns the session service.
func NewService(cfg *config.Config) *Service { return &Service{cfg: cfg} }

// Cookie is the Set-Cookie value for the refresh token; "" expires it.
func (s *Service) Cookie(token string) string {
	maxAge := cookieMaxAge
	if token == "" {
		maxAge = 0
	}
	c := CookieName + "=" + token + "; Path=" + cookiePath + "; Max-Age=" + strconv.Itoa(maxAge) + "; HttpOnly; SameSite=Strict"
	if s.cfg.CookieSecure {
		c += "; Secure"
	}
	return c
}

// CookieValue finds the refresh token in a Cookie header.
func CookieValue(header string) string {
	for _, pair := range strings.Split(header, ";") {
		name, value, ok := strings.Cut(pair, "=")
		if ok && strings.TrimSpace(name) == CookieName {
			if v := strings.TrimSpace(value); v != "" {
				return v
			}
		}
	}
	return ""
}

// Access is the response of signup, login and refresh.
type Access struct {
	AccessToken string      `json:"access_token"`
	TokenType   string      `json:"token_type"`
	ExpiresIn   int64       `json:"expires_in"`
	SessionID   int64       `json:"session_id"`
	User        *users.JSON `json:"user,omitempty"`
}

// Access signs an access token for the session.
func (s *Service) Access(userID, sessionID int64) Access {
	ttl := s.cfg.AccessTokenTTL
	return Access{
		AccessToken: security.SignAccessToken(userID, sessionID, time.Now().Unix(), ttl, s.cfg.JWTSecret),
		TokenType:   "Bearer",
		ExpiresIn:   ttl,
		SessionID:   sessionID,
	}
}

// PurgeExpired deletes the user's expired sessions.
func PurgeExpired(ctx context.Context, ex db.Executor, userID int64) error {
	_, err := ex.Exec(ctx, "DELETE FROM sessions WHERE user_id = $1 AND NOT ("+Alive("")+")", userID)
	return err
}

// Start creates a session (signup, login); it returns the body and the refresh token.
func (s *Service) Start(ctx context.Context, ex db.Executor, u *users.User, client Client) (Access, string, error) {
	if err := PurgeExpired(ctx, ex, u.ID); err != nil {
		return Access{}, "", err
	}
	refresh := security.RandomToken("rt_")
	var id int64
	err := ex.QueryRow(ctx,
		"INSERT INTO sessions (user_id, refresh_token_hash, user_agent, ip) VALUES ($1, $2, $3, $4) RETURNING id",
		u.ID, security.SHA256Hex(refresh), client.UserAgent, client.IP).Scan(&id)
	if err != nil {
		return Access{}, "", err
	}
	body := s.Access(u.ID, id)
	j := u.JSON()
	body.User = &j
	return body, refresh, nil
}
