// Package users holds the user columns, row mapping and lookups shared by the modules.
package users

import (
	"context"

	"taskly/backends/go/internal/db"
)

// Columns are scanned by (*User).Dest, in this order.
const Columns = "id, email, full_name, email_verified, plan, is_admin, is_active, @TS(created_at) AS created_at"

// QualifiedColumns is Columns for a query where users is aliased u.
const QualifiedColumns = "u.id, u.email, u.full_name, u.email_verified, u.plan, u.is_admin, u.is_active, @TS(u.created_at) AS created_at"

// User is a row of users, without the password hash.
type User struct {
	ID            int64
	Email         string
	FullName      string
	EmailVerified bool
	Plan          string
	IsAdmin       bool
	IsActive      bool
	CreatedAt     string
}

// Dest are the scan destinations for Columns.
func (u *User) Dest() []any {
	return []any{&u.ID, &u.Email, &u.FullName, &u.EmailVerified, &u.Plan, &u.IsAdmin, &u.IsActive, &u.CreatedAt}
}

// JSON is the public User object (spec/api/openapi.yaml, User).
type JSON struct {
	ID            int64  `json:"id"`
	Email         string `json:"email"`
	FullName      string `json:"full_name"`
	EmailVerified bool   `json:"email_verified"`
	Plan          string `json:"plan"`
	IsAdmin       bool   `json:"is_admin"`
	CreatedAt     string `json:"created_at"`
}

// JSON returns the public representation.
func (u *User) JSON() JSON {
	return JSON{u.ID, u.Email, u.FullName, u.EmailVerified, u.Plan, u.IsAdmin, u.CreatedAt}
}

// Load returns the user with this id, or nil.
func Load(ctx context.Context, ex db.Executor, id int64) (*User, error) {
	return One(ex.QueryRow(ctx, "SELECT "+Columns+" FROM users WHERE id = $1", id))
}

// One scans a row of Columns; nil when there is none.
func One(row db.Row) (*User, error) {
	u := &User{}
	switch err := row.Scan(u.Dest()...); err {
	case nil:
		return u, nil
	case db.ErrNoRows:
		return nil, nil
	default:
		return nil, err
	}
}

// PasswordHash returns the stored hash, or "" when there is no such user.
func PasswordHash(ctx context.Context, ex db.Executor, id int64) (string, error) {
	var hash string
	err := ex.QueryRow(ctx, "SELECT password_hash FROM users WHERE id = $1", id).Scan(&hash)
	if err == db.ErrNoRows {
		return "", nil
	}
	return hash, err
}
