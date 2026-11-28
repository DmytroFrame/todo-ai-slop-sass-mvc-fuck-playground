// Package ratelimit is an in-process fixed-window rate limiter (spec/README.md §5).
// State is per process.
package ratelimit

import "sync"

const (
	window  = 60
	maxKeys = 100_000
)

type entry struct {
	start int64
	count int
}

// Limiter counts requests per key in fixed one-minute windows.
type Limiter struct {
	mu      sync.Mutex
	windows map[string]*entry
}

// New returns an empty limiter.
func New() *Limiter { return &Limiter{windows: map[string]*entry{}} }

// Check counts one request for key at unix time now. It returns 0 when allowed,
// otherwise the seconds to wait. limit 0 disables the check.
func (l *Limiter) Check(key string, limit int, now int64) int64 {
	if limit <= 0 {
		return 0
	}
	start := now - now%window
	l.mu.Lock()
	defer l.mu.Unlock()
	if len(l.windows) >= maxKeys {
		for k, w := range l.windows {
			if w.start != start {
				delete(l.windows, k)
			}
		}
	}
	w := l.windows[key]
	if w == nil {
		w = &entry{start: start}
		l.windows[key] = w
	} else if w.start != start {
		w.start, w.count = start, 0
	}
	if w.count >= limit {
		return start + window - now
	}
	w.count++
	return 0
}
