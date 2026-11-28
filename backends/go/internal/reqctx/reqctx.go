// Package reqctx carries per-request state that lower layers need without
// threading it through every call: whether reads may use a replica, and the
// timings behind the Server-Timing header. A *State is a context.Context, so it
// is passed to the database drivers as is.
package reqctx

import (
	"context"
	"sync/atomic"
	"time"
)

type key struct{}

// State of one HTTP request. Durations are atomics: a request may hash a password
// on another goroutine while it waits.
type State struct {
	context.Context
	// IP is the client address (the left-most X-Forwarded-For with TRUST_PROXY).
	IP string
	// Reading: GET/HEAD and no write yet, so data reads may go to a replica.
	Reading atomic.Bool
	db      atomic.Int64
	pool    atomic.Int64
	hash    atomic.Int64
	queries atomic.Int64
}

// New returns the state of a request, rooted at parent.
func New(parent context.Context, reading bool) *State {
	s := &State{Context: parent}
	s.Reading.Store(reading)
	return s
}

// Value makes the state findable from any context derived from it.
func (s *State) Value(k any) any {
	if _, ok := k.(key); ok {
		return s
	}
	return s.Context.Value(k)
}

// From returns the request state of ctx, or nil (commands, tests).
func From(ctx context.Context) *State {
	if s, ok := ctx.(*State); ok {
		return s
	}
	if ctx == nil {
		return nil
	}
	s, _ := ctx.Value(key{}).(*State)
	return s
}

// AddDB records one database call.
func AddDB(ctx context.Context, d time.Duration) {
	if s := From(ctx); s != nil {
		s.db.Add(int64(d))
		s.queries.Add(1)
	}
}

// AddPool records time spent waiting for a pooled connection.
func AddPool(ctx context.Context, d time.Duration) {
	if s := From(ctx); s != nil {
		s.pool.Add(int64(d))
	}
}

// AddHash records password hashing, including the wait for a hashing slot.
func AddHash(ctx context.Context, d time.Duration) {
	if s := From(ctx); s != nil {
		s.hash.Add(int64(d))
	}
}

// Timings returns db, pool and hash time and the number of queries.
func (s *State) Timings() (db, pool, hash time.Duration, queries int64) {
	return time.Duration(s.db.Load()), time.Duration(s.pool.Load()), time.Duration(s.hash.Load()), s.queries.Load()
}
