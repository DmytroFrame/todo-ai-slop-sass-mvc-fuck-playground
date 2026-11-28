// Package db runs SQL written once with portable markers (dialect.go) and $1, $2…
// parameters on PostgreSQL (pgx) or SQLite (modernc.org/sqlite), and decides where
// each read goes (spec/README.md §6, "Read replicas").
package db

import (
	"context"
	"errors"
	"strings"
	"sync/atomic"
	"time"

	"taskly/backends/go/internal/reqctx"
)

// ErrNoRows is returned by Row.Scan when the query matched nothing, on either engine.
var ErrNoRows = errors.New("db: no rows")

// Row is the result of QueryRow; Scan returns ErrNoRows when there is none.
type Row interface {
	Scan(dest ...any) error
}

// Scanner is one row of a multi-row result.
type Scanner interface {
	Scan(dest ...any) error
}

// Executor runs statements. Scan destinations: *int64, *bool, *string, and **string /
// **int64 for nullable columns — both engines convert to these.
type Executor interface {
	Engine() Engine
	QueryRow(ctx context.Context, sql string, args ...any) Row
	// Query calls each for every row.
	Query(ctx context.Context, sql string, args []any, each func(Scanner) error) error
	// Exec returns the number of rows changed.
	Exec(ctx context.Context, sql string, args ...any) (int64, error)
}

// Database is a pool of connections to one database.
type Database interface {
	Executor
	// Tx runs fn in a write transaction (SQLite: BEGIN IMMEDIATE); an error rolls back.
	Tx(ctx context.Context, fn func(tx Tx) error) error
	Ping(ctx context.Context) error
	Close()
}

// Tx is an open transaction.
type Tx interface {
	Executor
	// Script runs a multi-statement script verbatim: no markers, no parameters (migrations).
	Script(ctx context.Context, sql string) error
}

// Open connects to a postgresql:// or sqlite:/// URL.
func Open(ctx context.Context, url string, poolSize int) (Database, error) {
	if strings.HasPrefix(url, "sqlite:///") {
		return OpenSQLite(url, poolSize)
	}
	return OpenPostgres(ctx, url, poolSize)
}

// timed runs fn and counts it as one database call of the request.
func timed(ctx context.Context, fn func() error) error {
	if reqctx.From(ctx) == nil {
		return fn()
	}
	started := time.Now()
	err := fn()
	reqctx.AddDB(ctx, time.Since(started))
	return err
}

const writeSlots = 65536

// Databases is the primary and, optionally, a read replica.
type Databases struct {
	// Primary takes every write, and the reads that must see them (authentication).
	Primary           Database
	Replica           Database
	readAfterWrite    time.Duration
	lastWriteUnixNano [writeSlots]atomic.Int64 // by user id modulo writeSlots
}

// NewDatabases wraps opened databases; replica may be nil.
func NewDatabases(primary, replica Database, readAfterWrite time.Duration) *Databases {
	return &Databases{Primary: primary, Replica: replica, readAfterWrite: readAfterWrite}
}

// Reader is where this request reads userID's data (0: data of no particular user):
// a replica during GET/HEAD, unless the user wrote within READ_AFTER_WRITE_SECONDS.
func (d *Databases) Reader(ctx context.Context, userID int64) Executor {
	if d.Replica == nil {
		return d.Primary
	}
	st := reqctx.From(ctx)
	if st == nil || !st.Reading.Load() {
		return d.Primary
	}
	if userID > 0 {
		last := d.lastWriteUnixNano[userID%writeSlots].Load()
		if last != 0 && time.Since(time.Unix(0, last)) < d.readAfterWrite {
			return d.Primary
		}
	}
	return d.Replica
}

// NoteWrite sends userID's reads to the primary for READ_AFTER_WRITE_SECONDS.
func (d *Databases) NoteWrite(userID int64) {
	if d.Replica != nil && userID > 0 {
		d.lastWriteUnixNano[userID%writeSlots].Store(time.Now().UnixNano())
	}
}

// Close closes every pool.
func (d *Databases) Close() {
	d.Primary.Close()
	if d.Replica != nil {
		d.Replica.Close()
	}
}
