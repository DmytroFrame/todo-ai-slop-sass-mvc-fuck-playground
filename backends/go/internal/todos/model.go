// Package todos implements /api/v1/todos: a JWT or a personal API token, and a
// confirmed email.
package todos

import (
	"strings"

	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/validate"
)

var writable = []string{"title", "notes", "priority", "due_date", "is_done"}

var priorities = []string{"low", "medium", "high"}

// Columns are scanned by (*Todo).dest.
const columns = "id, title, notes, priority, @DATE_TEXT(due_date) AS due_date, is_done, " +
	"@TS(completed_at) AS completed_at, @TS(created_at) AS created_at, @TS(updated_at) AS updated_at"

// order is the same as the other backends'; qualified so the text aliases aren't sorted on.
const order = " ORDER BY todos.is_done, todos.priority DESC, todos.due_date ASC NULLS LAST, todos.created_at DESC, todos.id DESC"

// Todo is a row of todos.
type Todo struct {
	ID          int64
	Title       string
	Notes       string
	Priority    int64 // 1 low, 2 medium, 3 high
	DueDate     *string
	IsDone      bool
	CompletedAt *string
	CreatedAt   string
	UpdatedAt   string
}

func (t *Todo) dest() []any {
	return []any{&t.ID, &t.Title, &t.Notes, &t.Priority, &t.DueDate, &t.IsDone, &t.CompletedAt, &t.CreatedAt, &t.UpdatedAt}
}

// JSON is the public Todo object.
type JSON struct {
	ID          int64   `json:"id"`
	Title       string  `json:"title"`
	Notes       string  `json:"notes"`
	Priority    string  `json:"priority"`
	DueDate     *string `json:"due_date"`
	IsDone      bool    `json:"is_done"`
	CompletedAt *string `json:"completed_at"`
	CreatedAt   string  `json:"created_at"`
	UpdatedAt   string  `json:"updated_at"`
}

func (t *Todo) JSON() JSON {
	p := "medium"
	if t.Priority >= 1 && int(t.Priority) <= len(priorities) {
		p = priorities[t.Priority-1]
	}
	return JSON{t.ID, t.Title, t.Notes, p, t.DueDate, t.IsDone, t.CompletedAt, t.CreatedAt, t.UpdatedAt}
}

// Input are the writable fields.
type Input struct {
	Title    string
	Notes    string
	Priority int64
	DueDate  *string
	IsDone   bool
}

func emptyInput() Input { return Input{Priority: 2} }

func (t *Todo) input() Input {
	return Input{Title: t.Title, Notes: t.Notes, Priority: t.Priority, DueDate: t.DueDate, IsDone: t.IsDone}
}

// dueDateArg is the due date as a query parameter (NULL when unset).
func (in Input) dueDateArg() any {
	if in.DueDate == nil {
		return nil
	}
	return *in.DueDate
}

func noNUL(s string) bool { return strings.IndexByte(s, 0) < 0 }

// apply overlays the fields present in body onto base and validates the result,
// reporting every field's errors at once.
func apply(base Input, body *api.Body) (Input, error) {
	t := base
	errs := &api.FieldErrors{}

	if body.Has("title") {
		if v, ok := body.StringValue("title"); ok && noNUL(v) {
			t.Title = v
		} else {
			errs.Add("title", "Must be a string.")
		}
	}
	if !errs.Has("title") {
		if strings.TrimSpace(t.Title) == "" {
			errs.Add("title", "This field is required.")
		} else if validate.Len(t.Title) > 200 {
			errs.Add("title", "Ensure this field has at most 200 characters.")
		}
	}

	switch body.Kind("notes") {
	case api.Absent:
	case api.Null:
		t.Notes = ""
	default:
		v, ok := body.StringValue("notes")
		switch {
		case !ok || !noNUL(v):
			errs.Add("notes", "Must be a string.")
		case validate.Len(v) > 10_000:
			errs.Add("notes", "Notes are too long.")
		default:
			t.Notes = v
		}
	}

	if body.Has("priority") {
		v, _ := body.StringValue("priority")
		i := -1
		for n, p := range priorities {
			if strings.ToLower(v) == p {
				i = n
			}
		}
		if i >= 0 {
			t.Priority = int64(i + 1)
		} else {
			errs.Add("priority", "Use low, medium or high.")
		}
	}

	switch body.Kind("due_date") {
	case api.Absent:
	case api.Null:
		t.DueDate = nil
	default:
		if v, ok := body.StringValue("due_date"); ok && validate.Date(v) {
			t.DueDate = &v
		} else {
			errs.Add("due_date", "Enter a valid date (YYYY-MM-DD).")
		}
	}

	if body.Has("is_done") {
		if v, ok := body.BoolValue("is_done"); ok {
			t.IsDone = v
		} else {
			errs.Add("is_done", "Must be a boolean.")
		}
	}

	return t, errs.Check()
}

// statusCondition maps the status filter to SQL: constant strings only, never user input.
func statusCondition(status string) (string, bool) {
	switch status {
	case "all":
		return "TRUE", true
	case "active":
		return "NOT is_done", true
	case "done":
		return "is_done", true
	case "overdue":
		return "NOT is_done AND due_date < CURRENT_DATE", true
	}
	return "", false
}
