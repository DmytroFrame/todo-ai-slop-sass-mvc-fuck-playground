// Package auth implements /api/v1/auth/*: signup, login, refresh, email
// verification and password reset.
package auth

import (
	"context"
	"strconv"

	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/app"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/security"
	"taskly/backends/go/internal/session"
	"taskly/backends/go/internal/users"
	"taskly/backends/go/internal/validate"
)

type emailKind struct {
	purpose string
	ttl     int64 // seconds
}

var (
	verifyKind = emailKind{"verify_email", 3 * 24 * 3600}
	resetKind  = emailKind{"password_reset", 3600}
)

func invalidLink() *api.Error {
	return api.NewError(400, "This link is invalid or has expired.", "invalid_token")
}

// Service holds the auth flows.
type Service struct{ c *app.Container }

// NewService returns the auth service.
func NewService(c *app.Container) *Service { return &Service{c: c} }

// Signup creates an unverified account and its first session.
func (s *Service) Signup(ctx context.Context, email, password, fullName string, client session.Client) (session.Access, string, error) {
	email, problem := validate.Email(email)
	if problem != "" {
		return session.Access{}, "", api.Field("email", problem)
	}
	if problem := validate.Password(password, email); problem != "" {
		return session.Access{}, "", api.Field("password", problem)
	}
	if validate.Len(fullName) > 150 {
		return session.Access{}, "", api.Field("full_name", "Ensure this field has at most 150 characters.")
	}

	hash := s.c.Passwords.Hash(ctx, password) // before touching the database: no connection held
	primary := s.c.DBs.Primary
	u, err := users.One(primary.QueryRow(ctx,
		"INSERT INTO users (email, password_hash, full_name) VALUES ($1, $2, $3) RETURNING "+users.Columns,
		email, hash, fullName))
	if err != nil {
		if db.IsUniqueViolation(err) {
			return session.Access{}, "", api.Field("email", "An account with this email already exists.").WithStatus(409)
		}
		return session.Access{}, "", err
	}
	if err := s.sendVerification(ctx, primary, u); err != nil {
		return session.Access{}, "", err
	}
	return s.c.Sessions.Start(ctx, primary, u, client)
}

// Login checks the password and starts a session.
func (s *Service) Login(ctx context.Context, email, password string, client session.Client) (session.Access, string, error) {
	primary := s.c.DBs.Primary
	u := &users.User{}
	var stored string
	err := primary.QueryRow(ctx, "SELECT "+users.Columns+", password_hash FROM users WHERE email = $1",
		validate.NormalizeEmail(email)).Scan(append(u.Dest(), &stored)...)
	if err != nil && err != db.ErrNoRows {
		return session.Access{}, "", err
	}
	// Always hash, so the response time doesn't reveal whether the email exists.
	check := s.c.Passwords.Verify(ctx, password, stored)
	if err == db.ErrNoRows || !check.Valid || !u.IsActive {
		return session.Access{}, "", api.NewError(401, "Invalid email or password.")
	}
	if check.NeedsRehash {
		hash := s.c.Passwords.Hash(ctx, password)
		_, err = primary.Exec(ctx, "UPDATE users SET password_hash = $2, last_login_at = @NOW WHERE id = $1", u.ID, hash)
	} else {
		_, err = primary.Exec(ctx, "UPDATE users SET last_login_at = @NOW WHERE id = $1", u.ID)
	}
	if err != nil {
		return session.Access{}, "", err
	}
	return s.c.Sessions.Start(ctx, primary, u, client)
}

// Refresh rotates the refresh token. One UPDATE, no transaction: the row is locked
// only while it is updated. A concurrent refresh with the same token re-checks the
// condition after this one commits, finds the token rotated away and is treated as
// a replay. ok is false when the session can't be refreshed.
func (s *Service) Refresh(ctx context.Context, token string, client session.Client) (body session.Access, fresh string, ok bool, err error) {
	hash := security.SHA256Hex(token)
	fresh = security.RandomToken("rt_")
	primary := s.c.DBs.Primary
	var id, userID int64
	err = primary.QueryRow(ctx,
		`UPDATE sessions SET previous_refresh_token_hash = refresh_token_hash, refresh_token_hash = $2,
		   last_used_at = @NOW, user_agent = $3, ip = $4
		 WHERE refresh_token_hash = $1 AND `+session.Alive("")+`
		   AND EXISTS (SELECT 1 FROM users u WHERE u.id = sessions.user_id AND u.is_active)
		 RETURNING id, user_id`,
		hash, security.SHA256Hex(fresh), client.UserAgent, client.IP).Scan(&id, &userID)
	switch err {
	case nil:
		return s.c.Sessions.Access(userID, id), fresh, true, nil
	case db.ErrNoRows:
	default:
		return session.Access{}, "", false, err
	}

	// Not rotated: an expired session, an inactive user, or a previous (copied) token.
	err = primary.Query(ctx,
		`DELETE FROM sessions WHERE refresh_token_hash = $1 OR previous_refresh_token_hash = $1
		 RETURNING id, user_id, COALESCE(previous_refresh_token_hash = $1, FALSE) AS replayed`,
		[]any{hash}, func(row db.Scanner) error {
			var sid, uid int64
			var replayed bool
			if err := row.Scan(&sid, &uid, &replayed); err != nil {
				return err
			}
			if replayed {
				s.c.Log.Warn("refresh token replay: session ended", "user", uid, "session", sid)
			}
			return nil
		})
	return session.Access{}, "", false, err
}

// VerifyEmail consumes a verification link.
func (s *Service) VerifyEmail(ctx context.Context, token string) (*users.User, error) {
	primary := s.c.DBs.Primary
	userID, err := consume(ctx, primary, token, verifyKind.purpose)
	if err != nil {
		return nil, err
	}
	if userID == 0 {
		return nil, invalidLink()
	}
	u, err := users.One(primary.QueryRow(ctx, "UPDATE users SET email_verified = TRUE WHERE id = $1 RETURNING "+users.Columns, userID))
	if err != nil {
		return nil, err
	}
	if u == nil {
		return nil, invalidLink()
	}
	return u, nil
}

// ResendVerification sends another link, at most one a minute.
func (s *Service) ResendVerification(ctx context.Context, u *users.User) error {
	if u.EmailVerified {
		return api.NewError(400, "Your email is already confirmed.", "already_verified")
	}
	primary := s.c.DBs.Primary
	left, err := cooldownLeft(ctx, primary, u.ID, verifyKind.purpose)
	if err != nil {
		return err
	}
	if left > 0 {
		return api.NewError(429, "Please wait before requesting another email.").Header("Retry-After", strconv.FormatInt(left, 10))
	}
	return s.sendVerification(ctx, primary, u)
}

// RequestPasswordReset never reveals whether the account exists.
func (s *Service) RequestPasswordReset(ctx context.Context, email string) error {
	primary := s.c.DBs.Primary
	var id int64
	var address string
	var active bool
	err := primary.QueryRow(ctx, "SELECT id, email, is_active FROM users WHERE email = $1",
		validate.NormalizeEmail(email)).Scan(&id, &address, &active)
	if err == db.ErrNoRows || (err == nil && !active) {
		return nil
	}
	if err != nil {
		return err
	}
	left, err := cooldownLeft(ctx, primary, id, resetKind.purpose)
	if err != nil || left > 0 {
		return err
	}
	token, err := createEmailToken(ctx, primary, id, resetKind)
	if err != nil {
		return err
	}
	site := s.c.Config.SiteName
	s.c.Mailer.Send(address, "Reset your "+site+" password",
		"Hi,\n\nSomeone requested a password reset for your "+site+" account.\n"+
			"To choose a new password, open this link (valid for 1 hour):\n\n"+
			s.c.Config.AppURL+"/reset-password?token="+token+"\n\n"+
			"If it wasn't you, just ignore this email.\n\n— The "+site+" team")
	return nil
}

// ConfirmPasswordReset sets a new password from a reset link and ends every session.
// The link is checked and the password hashed before the transaction (no connection
// is held while hashing); the transaction then consumes the link, so a concurrent
// use of the same link fails, and an invalid new password leaves the link usable.
func (s *Service) ConfirmPasswordReset(ctx context.Context, token, newPassword string) error {
	primary := s.c.DBs.Primary
	tokenHash := security.SHA256Hex(token)
	var userID int64
	err := primary.QueryRow(ctx,
		"SELECT user_id FROM email_tokens WHERE token_hash = $1 AND purpose = $2 AND used_at IS NULL AND expires_at > @NOW",
		tokenHash, resetKind.purpose).Scan(&userID)
	if err == db.ErrNoRows {
		return invalidLink()
	}
	if err != nil {
		return err
	}
	u, err := users.Load(ctx, primary, userID)
	if err != nil {
		return err
	}
	if u == nil {
		return invalidLink()
	}
	if problem := validate.Password(newPassword, u.Email); problem != "" {
		return api.Field("new_password", problem)
	}
	hash := s.c.Passwords.Hash(ctx, newPassword)

	return primary.Tx(ctx, func(tx db.Tx) error {
		consumed, err := consume(ctx, tx, token, resetKind.purpose)
		if err != nil {
			return err
		}
		if consumed != u.ID {
			return invalidLink()
		}
		// The link proves mailbox ownership, so the email counts as verified.
		if _, err := tx.Exec(ctx, "UPDATE users SET password_hash = $2, email_verified = TRUE WHERE id = $1", u.ID, hash); err != nil {
			return err
		}
		if _, err := tx.Exec(ctx, "UPDATE email_tokens SET used_at = @NOW WHERE user_id = $1 AND purpose = $2 AND used_at IS NULL",
			u.ID, resetKind.purpose); err != nil {
			return err
		}
		// Whoever knew the old password may be signed in somewhere: end every session.
		_, err = tx.Exec(ctx, "DELETE FROM sessions WHERE user_id = $1", u.ID)
		return err
	})
}

func (s *Service) sendVerification(ctx context.Context, ex db.Executor, u *users.User) error {
	token, err := createEmailToken(ctx, ex, u.ID, verifyKind)
	if err != nil {
		return err
	}
	site := s.c.Config.SiteName
	s.c.Mailer.Send(u.Email, "Confirm your email for "+site,
		"Hi,\n\nThanks for signing up for "+site+"! Please confirm your email address:\n\n"+
			s.c.Config.AppURL+"/verify-email?token="+token+"\n\n"+
			"If you didn't create an account, you can ignore this email.\n\n— The "+site+" team")
	return nil
}

func createEmailToken(ctx context.Context, ex db.Executor, userID int64, kind emailKind) (string, error) {
	raw := security.RandomToken("")
	_, err := ex.Exec(ctx,
		"INSERT INTO email_tokens (user_id, purpose, token_hash, expires_at) VALUES ($1, $2, $3, @IN_SECS($4))",
		userID, kind.purpose, security.SHA256Hex(raw), kind.ttl)
	return raw, err
}

// consume marks a one-time email token used; its user id if it was valid, else 0.
func consume(ctx context.Context, ex db.Executor, raw, purpose string) (int64, error) {
	var userID int64
	err := ex.QueryRow(ctx,
		`UPDATE email_tokens SET used_at = @NOW
		 WHERE token_hash = $1 AND purpose = $2 AND used_at IS NULL AND expires_at > @NOW
		 RETURNING user_id`,
		security.SHA256Hex(raw), purpose).Scan(&userID)
	if err == db.ErrNoRows {
		return 0, nil
	}
	return userID, err
}

// cooldownLeft is the seconds until another email of this purpose may be sent (0: now).
func cooldownLeft(ctx context.Context, ex db.Executor, userID int64, purpose string) (int64, error) {
	var wait *int64
	err := ex.QueryRow(ctx,
		"SELECT @SECS_UNTIL(@PLUS(MAX(created_at), '60 seconds')) AS wait FROM email_tokens WHERE user_id = $1 AND purpose = $2",
		userID, purpose).Scan(&wait)
	if err != nil || wait == nil || *wait < 0 {
		return 0, err
	}
	return *wait, nil
}
