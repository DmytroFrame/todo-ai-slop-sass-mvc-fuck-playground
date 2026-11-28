package todos

import (
	"context"
	"strconv"

	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/app"
	"taskly/backends/go/internal/db"
	"taskly/backends/go/internal/plans"
	"taskly/backends/go/internal/users"
)

// Service is todo CRUD.
type Service struct{ c *app.Container }

type listPage struct {
	Count   int64  `json:"count"`
	Limit   int64  `json:"limit"`
	Offset  int64  `json:"offset"`
	Results []JSON `json:"results"`
}

func (s *Service) list(ctx context.Context, u *users.User, status, q string, limit, offset int64) (*listPage, error) {
	condition, ok := statusCondition(status)
	if !ok {
		e := api.NewError(400, "Invalid status filter.")
		e.Allowed = []string{"all", "active", "done", "overdue"}
		return nil, e
	}
	ex := s.c.DBs.Reader(ctx, u.ID)
	pattern := api.LikePattern(q)
	where := " WHERE owner_id = $1 AND (" + condition + ") AND (title @ILIKE($2) OR notes @ILIKE($2))"
	p := &listPage{Limit: limit, Offset: offset, Results: []JSON{}}
	if err := ex.QueryRow(ctx, "SELECT count(*) FROM todos"+where, u.ID, pattern).Scan(&p.Count); err != nil {
		return nil, err
	}
	err := ex.Query(ctx, "SELECT "+columns+" FROM todos"+where+order+" LIMIT $3 OFFSET $4",
		[]any{u.ID, pattern, limit, offset}, func(row db.Scanner) error {
			var t Todo
			if err := row.Scan(t.dest()...); err != nil {
				return err
			}
			p.Results = append(p.Results, t.JSON())
			return nil
		})
	return p, err
}

func (s *Service) create(ctx context.Context, u *users.User, in Input) (*Todo, error) {
	plan := plans.Of(u.Plan)
	t := &Todo{}
	err := s.c.DBs.Primary.Tx(ctx, func(tx db.Tx) error {
		// Lock the user row so concurrent creates can't exceed the plan limit.
		var one int64
		if err := tx.QueryRow(ctx, "SELECT 1 FROM users WHERE id = $1 @FOR_UPDATE", u.ID).Scan(&one); err != nil {
			return err
		}
		if plan.MaxTodos != nil {
			var n int64
			if err := tx.QueryRow(ctx, "SELECT count(*) FROM todos WHERE owner_id = $1", u.ID).Scan(&n); err != nil {
				return err
			}
			if n >= int64(*plan.MaxTodos) {
				return api.NewError(403, "Your "+plan.Name+" plan allows up to "+strconv.Itoa(*plan.MaxTodos)+
					" tasks. Upgrade to Pro or delete some tasks.", "plan_limit_reached")
			}
		}
		return tx.QueryRow(ctx,
			`INSERT INTO todos (owner_id, title, notes, priority, due_date, is_done, completed_at)
			 VALUES ($1, $2, $3, $4, @DATE($5), @BOOL($6), CASE WHEN @BOOL($6) THEN @NOW END) RETURNING `+columns,
			u.ID, in.Title, in.Notes, in.Priority, in.dueDateArg(), in.IsDone).Scan(t.dest()...)
	})
	if err != nil {
		return nil, err
	}
	return t, nil
}

// get reads one todo; fresh reads the primary (before an update).
func (s *Service) get(ctx context.Context, u *users.User, id int64, fresh bool) (*Todo, error) {
	ex := s.c.DBs.Reader(ctx, u.ID)
	if fresh {
		ex = s.c.DBs.Primary
	}
	t := &Todo{}
	err := ex.QueryRow(ctx, "SELECT "+columns+" FROM todos WHERE id = $1 AND owner_id = $2", id, u.ID).Scan(t.dest()...)
	if err == db.ErrNoRows {
		return nil, api.NotFound()
	}
	return t, err
}

func (s *Service) update(ctx context.Context, u *users.User, id int64, in Input) (*Todo, error) {
	t := &Todo{}
	err := s.c.DBs.Primary.QueryRow(ctx,
		`UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = @DATE($6),
		   completed_at = CASE WHEN @BOOL($7) = is_done THEN completed_at WHEN @BOOL($7) THEN @NOW END,
		   is_done = @BOOL($7), updated_at = @NOW
		 WHERE id = $1 AND owner_id = $2 RETURNING `+columns,
		id, u.ID, in.Title, in.Notes, in.Priority, in.dueDateArg(), in.IsDone).Scan(t.dest()...)
	if err == db.ErrNoRows {
		return nil, api.NotFound()
	}
	return t, err
}

// Routes of /api/v1/todos.
func Routes(c *app.Container) []app.Route {
	s := &Service{c: c}
	primary := c.DBs.Primary
	const prefix = "/api/v1/todos"

	return []app.Route{
		{Method: "GET", Path: prefix, Handler: func(r *api.Req) error {
			u, err := c.Auth.Verified(r)
			if err != nil {
				return err
			}
			limit, offset, err := api.Paging(r)
			if err != nil {
				return err
			}
			status, present := r.Query("status")
			if !present {
				status = "all"
			}
			q, _ := r.Query("q")
			p, err := s.list(r.Ctx(), u, status, q, limit, offset)
			if err != nil {
				return err
			}
			return r.JSON(200, p)
		}},

		{Method: "POST", Path: prefix, Handler: func(r *api.Req) error {
			u, err := c.Auth.Verified(r)
			if err != nil {
				return err
			}
			body, err := r.Fields(writable...)
			if err != nil {
				return err
			}
			in, err := apply(emptyInput(), body)
			if err != nil {
				return err
			}
			t, err := s.create(r.Ctx(), u, in)
			if err != nil {
				return err
			}
			return r.JSON(201, t.JSON())
		}},

		{Method: "POST", Path: prefix + "/clear-completed", Handler: func(r *api.Req) error {
			u, err := c.Auth.Verified(r)
			if err != nil {
				return err
			}
			n, err := primary.Exec(r.Ctx(), "DELETE FROM todos WHERE owner_id = $1 AND is_done", u.ID)
			if err != nil {
				return err
			}
			return r.JSON(200, map[string]int64{"deleted": n})
		}},

		{Method: "GET", Path: prefix + "/:id", Handler: func(r *api.Req) error {
			u, err := c.Auth.Verified(r)
			if err != nil {
				return err
			}
			id, err := api.ParseID(r.Param("id"))
			if err != nil {
				return err
			}
			t, err := s.get(r.Ctx(), u, id, false)
			if err != nil {
				return err
			}
			return r.JSON(200, t.JSON())
		}},

		{Method: "PATCH", Path: prefix + "/:id", Handler: func(r *api.Req) error {
			u, err := c.Auth.Verified(r)
			if err != nil {
				return err
			}
			id, err := api.ParseID(r.Param("id"))
			if err != nil {
				return err
			}
			body, err := r.Fields(writable...)
			if err != nil {
				return err
			}
			current, err := s.get(r.Ctx(), u, id, true)
			if err != nil {
				return err
			}
			in, err := apply(current.input(), body)
			if err != nil {
				return err
			}
			t, err := s.update(r.Ctx(), u, id, in)
			if err != nil {
				return err
			}
			return r.JSON(200, t.JSON())
		}},

		{Method: "DELETE", Path: prefix + "/:id", Handler: func(r *api.Req) error {
			u, err := c.Auth.Verified(r)
			if err != nil {
				return err
			}
			id, err := api.ParseID(r.Param("id"))
			if err != nil {
				return err
			}
			n, err := primary.Exec(r.Ctx(), "DELETE FROM todos WHERE id = $1 AND owner_id = $2", id, u.ID)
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
