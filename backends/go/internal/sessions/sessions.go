// Package sessions implements /api/v1/sessions: the caller's sessions (devices).
package sessions

import (
	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/app"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/session"
)

type item struct {
	session.Row
	Current bool `json:"current"`
}

// Routes of /api/v1/sessions.
func Routes(c *app.Container) []app.Route {
	primary := c.DBs.Primary
	const prefix = "/api/v1/sessions"

	return []app.Route{
		{Method: "GET", Path: prefix, Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			// Purging is a write: list from the primary too.
			if err := session.PurgeExpired(r.Ctx(), primary, auth.User.ID); err != nil {
				return err
			}
			results := []item{}
			err = primary.Query(r.Ctx(),
				"SELECT "+session.Columns+" FROM sessions s WHERE s.user_id = $1 ORDER BY s.last_used_at DESC, s.id DESC",
				[]any{auth.User.ID}, func(row db.Scanner) error {
					var it item
					if err := row.Scan(it.Dest()...); err != nil {
						return err
					}
					it.Current = it.ID == auth.SessionID
					results = append(results, it)
					return nil
				})
			if err != nil {
				return err
			}
			return r.JSON(200, map[string]any{"results": results})
		}},

		{Method: "DELETE", Path: prefix, Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			raw, present := r.Query("keep_current")
			keepCurrent := false
			if present {
				switch raw {
				case "true", "1":
					keepCurrent = true
				case "false", "0":
				default:
					return api.NewError(400, "keep_current must be true or false.")
				}
			}
			var n int64
			if keepCurrent {
				n, err = primary.Exec(r.Ctx(), "DELETE FROM sessions WHERE user_id = $1 AND id <> $2", auth.User.ID, auth.SessionID)
			} else {
				n, err = primary.Exec(r.Ctx(), "DELETE FROM sessions WHERE user_id = $1", auth.User.ID)
			}
			if err != nil {
				return err
			}
			if !keepCurrent {
				r.AddCookie(c.Sessions.Cookie(""))
			}
			return r.JSON(200, map[string]int64{"deleted": n})
		}},

		{Method: "DELETE", Path: prefix + "/current", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			if _, err := primary.Exec(r.Ctx(), "DELETE FROM sessions WHERE id = $1", auth.SessionID); err != nil {
				return err
			}
			r.AddCookie(c.Sessions.Cookie(""))
			return r.NoContent()
		}},

		{Method: "DELETE", Path: prefix + "/:id", Handler: func(r *api.Req) error {
			auth, err := c.Auth.Session(r)
			if err != nil {
				return err
			}
			id, err := api.ParseID(r.Param("id"))
			if err != nil {
				return err
			}
			n, err := primary.Exec(r.Ctx(), "DELETE FROM sessions WHERE id = $1 AND user_id = $2", id, auth.User.ID)
			if err != nil {
				return err
			}
			if n == 0 {
				return api.NotFound()
			}
			if id == auth.SessionID {
				r.AddCookie(c.Sessions.Cookie(""))
			}
			return r.NoContent()
		}},
	}
}
