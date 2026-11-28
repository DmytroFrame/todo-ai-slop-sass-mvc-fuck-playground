package auth

import (
	"strconv"
	"time"

	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/app"
	"taskly/backends/go/internal/session"
)

func client(r *api.Req) session.Client { return session.Client{IP: r.IP(), UserAgent: r.UserAgent()} }

// Routes of /api/v1/auth.
func Routes(c *app.Container) []app.Route {
	s := NewService(c)
	const prefix = "/api/v1/auth"

	// Per-IP rate limit of the unauthenticated auth endpoints (spec/README.md §5).
	limited := func(fn api.Handler) api.Handler {
		return func(r *api.Req) error {
			if wait := c.Limiter.Check("auth|"+r.IP(), c.Config.AuthRateLimit, time.Now().Unix()); wait > 0 {
				return api.NewError(429, "Too many requests, slow down.").Header("Retry-After", strconv.FormatInt(wait, 10))
			}
			return fn(r)
		}
	}

	return []app.Route{
		{Method: "POST", Path: prefix + "/signup", Handler: limited(func(r *api.Req) error {
			body, err := r.Fields("email", "password", "full_name")
			if err != nil {
				return err
			}
			email, err := body.RequiredStr("email")
			if err != nil {
				return err
			}
			password, err := body.RequiredStr("password")
			if err != nil {
				return err
			}
			fullName, _, err := body.Str("full_name")
			if err != nil {
				return err
			}
			access, refresh, err := s.Signup(r.Ctx(), email, password, fullName, client(r))
			if err != nil {
				return err
			}
			r.AddCookie(c.Sessions.Cookie(refresh))
			return r.JSON(201, access)
		})},

		{Method: "POST", Path: prefix + "/login", Handler: limited(func(r *api.Req) error {
			body, err := r.Fields("email", "password")
			if err != nil {
				return err
			}
			email, err := body.RequiredStr("email")
			if err != nil {
				return err
			}
			password, err := body.RequiredStr("password")
			if err != nil {
				return err
			}
			access, refresh, err := s.Login(r.Ctx(), email, password, client(r))
			if err != nil {
				return err
			}
			r.AddCookie(c.Sessions.Cookie(refresh))
			return r.JSON(200, access)
		})},

		{Method: "POST", Path: prefix + "/refresh", Handler: limited(func(r *api.Req) error {
			if !r.HasHeader("X-Requested-With") {
				return api.NewError(403, "Missing X-Requested-With header.", "csrf_check_failed")
			}
			if _, err := r.Fields(); err != nil {
				return err
			}
			rejected := api.NewError(401, "Invalid or expired session.").Header("Set-Cookie", c.Sessions.Cookie(""))
			token := session.CookieValue(r.Header("Cookie"))
			if token == "" {
				return rejected
			}
			access, fresh, ok, err := s.Refresh(r.Ctx(), token, client(r))
			if err != nil {
				return err
			}
			if !ok {
				return rejected
			}
			r.AddCookie(c.Sessions.Cookie(fresh))
			return r.JSON(200, access)
		})},

		{Method: "POST", Path: prefix + "/verify-email", Handler: limited(func(r *api.Req) error {
			body, err := r.Fields("token")
			if err != nil {
				return err
			}
			token, err := body.RequiredStr("token")
			if err != nil {
				return err
			}
			u, err := s.VerifyEmail(r.Ctx(), token)
			if err != nil {
				return err
			}
			return r.JSON(200, map[string]any{"user": u.JSON()})
		})},

		{Method: "POST", Path: prefix + "/resend-verification", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			if err := s.ResendVerification(r.Ctx(), auth.User); err != nil {
				return err
			}
			return r.JSON(202, map[string]string{"detail": "Verification email sent."})
		}},

		{Method: "POST", Path: prefix + "/password-reset", Handler: limited(func(r *api.Req) error {
			body, err := r.Fields("email")
			if err != nil {
				return err
			}
			email, err := body.RequiredStr("email")
			if err != nil {
				return err
			}
			if err := s.RequestPasswordReset(r.Ctx(), email); err != nil {
				return err
			}
			return r.JSON(202, map[string]string{"detail": "If an account exists for that email, a reset link is on its way."})
		})},

		{Method: "POST", Path: prefix + "/password-reset/confirm", Handler: limited(func(r *api.Req) error {
			body, err := r.Fields("token", "new_password")
			if err != nil {
				return err
			}
			token, err := body.RequiredStr("token")
			if err != nil {
				return err
			}
			password, err := body.RequiredStr("new_password")
			if err != nil {
				return err
			}
			if err := s.ConfirmPasswordReset(r.Ctx(), token, password); err != nil {
				return err
			}
			r.AddCookie(c.Sessions.Cookie(""))
			return r.NoContent()
		})},
	}
}
