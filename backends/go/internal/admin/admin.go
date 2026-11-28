// Package admin implements /api/v1/admin/*: every user and session. Listings read
// from a replica when there is one (they may lag by the replication delay).
package admin

import (
	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/app"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/session"
	"taskly/backends/go/internal/users"
)

type adminUser struct {
	users.JSON
	IsActive     bool    `json:"is_active"`
	LastLoginAt  *string `json:"last_login_at"`
	SessionCount int64   `json:"session_count"`
}

type sessionOwner struct {
	ID    int64  `json:"id"`
	Email string `json:"email"`
}

type adminSession struct {
	session.Row
	User sessionOwner `json:"user"`
}

type page[T any] struct {
	Count   int64 `json:"count"`
	Limit   int64 `json:"limit"`
	Offset  int64 `json:"offset"`
	Results []T   `json:"results"`
}

// Routes of /api/v1/admin.
func Routes(c *app.Container) []app.Route {
	primary := c.DBs.Primary
	const prefix = "/api/v1/admin"

	return []app.Route{
		{Method: "GET", Path: prefix + "/users", Handler: func(r *api.Req) error {
			if _, err := c.Auth.Admin(r); err != nil {
				return err
			}
			limit, offset, err := api.Paging(r)
			if err != nil {
				return err
			}
			q, _ := r.Query("q")
			pattern := api.LikePattern(q)
			ex := c.DBs.Reader(r.Ctx(), 0)
			const where = " WHERE email @ILIKE($1) OR full_name @ILIKE($1)"
			p := page[adminUser]{Limit: limit, Offset: offset, Results: []adminUser{}}
			if err := ex.QueryRow(r.Ctx(), "SELECT count(*) FROM users"+where, pattern).Scan(&p.Count); err != nil {
				return err
			}
			err = ex.Query(r.Ctx(),
				"SELECT "+users.Columns+", @TS(last_login_at) AS last_login_at, "+
					"(SELECT count(*) FROM sessions s WHERE s.user_id = users.id AND "+session.Alive("s.")+") AS session_count "+
					"FROM users"+where+" ORDER BY users.created_at DESC, users.id DESC LIMIT $2 OFFSET $3",
				[]any{pattern, limit, offset}, func(row db.Scanner) error {
					var u users.User
					var a adminUser
					if err := row.Scan(append(u.Dest(), &a.LastLoginAt, &a.SessionCount)...); err != nil {
						return err
					}
					a.JSON, a.IsActive = u.JSON(), u.IsActive
					p.Results = append(p.Results, a)
					return nil
				})
			if err != nil {
				return err
			}
			return r.JSON(200, p)
		}},

		{Method: "DELETE", Path: prefix + "/users/:id/sessions", Handler: func(r *api.Req) error {
			if _, err := c.Auth.Admin(r); err != nil {
				return err
			}
			id, err := api.ParseID(r.Param("id"))
			if err != nil {
				return err
			}
			var one int64
			switch err := primary.QueryRow(r.Ctx(), "SELECT 1 FROM users WHERE id = $1", id).Scan(&one); err {
			case nil:
			case db.ErrNoRows:
				return api.NotFound()
			default:
				return err
			}
			n, err := primary.Exec(r.Ctx(), "DELETE FROM sessions WHERE user_id = $1", id)
			if err != nil {
				return err
			}
			return r.JSON(200, map[string]int64{"deleted": n})
		}},

		{Method: "GET", Path: prefix + "/sessions", Handler: func(r *api.Req) error {
			if _, err := c.Auth.Admin(r); err != nil {
				return err
			}
			limit, offset, err := api.Paging(r)
			if err != nil {
				return err
			}
			var userID int64
			if raw, ok := r.Query("user_id"); ok {
				id, err := api.ParseID(raw)
				if err != nil {
					return api.NewError(400, "user_id must be a positive integer.")
				}
				userID = id
			}
			ex := c.DBs.Reader(r.Ctx(), 0)
			where := " WHERE (@INT($1) = 0 OR s.user_id = @INT($1)) AND " + session.Alive("s.")
			p := page[adminSession]{Limit: limit, Offset: offset, Results: []adminSession{}}
			if err := ex.QueryRow(r.Ctx(), "SELECT count(*) FROM sessions s"+where, userID).Scan(&p.Count); err != nil {
				return err
			}
			err = ex.Query(r.Ctx(),
				"SELECT "+session.Columns+", u.id, u.email FROM sessions s JOIN users u ON u.id = s.user_id"+where+
					" ORDER BY s.last_used_at DESC, s.id DESC LIMIT $2 OFFSET $3",
				[]any{userID, limit, offset}, func(row db.Scanner) error {
					var s adminSession
					if err := row.Scan(append(s.Dest(), &s.User.ID, &s.User.Email)...); err != nil {
						return err
					}
					p.Results = append(p.Results, s)
					return nil
				})
			if err != nil {
				return err
			}
			return r.JSON(200, p)
		}},

		{Method: "DELETE", Path: prefix + "/sessions/:id", Handler: func(r *api.Req) error {
			if _, err := c.Auth.Admin(r); err != nil {
				return err
			}
			id, err := api.ParseID(r.Param("id"))
			if err != nil {
				return err
			}
			n, err := primary.Exec(r.Ctx(), "DELETE FROM sessions WHERE id = $1", id)
			if err != nil {
				return err
			}
			if n == 0 {
				return api.NotFound()
			}
			return r.NoContent()
		}},
	}
}
