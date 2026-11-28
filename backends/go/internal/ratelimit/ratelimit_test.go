package ratelimit

import (
	"strconv"
	"testing"
)

func TestFixedWindow(t *testing.T) {
	l := New()
	const now = 1_000_040 // 1_000_020 starts a window: 20 s in (windows start at multiples of 60)
	for i := 0; i < 3; i++ {
		if wait := l.Check("ip", 3, now); wait != 0 {
			t.Fatalf("request %d limited", i+1)
		}
	}
	if wait := l.Check("ip", 3, now); wait != 40 {
		t.Fatalf("Retry-After = %d, want 40", wait)
	}
	if wait := l.Check("other", 3, now); wait != 0 {
		t.Fatal("keys share a window")
	}
	if wait := l.Check("ip", 3, now+40); wait != 0 {
		t.Fatal("the next window did not reset the count")
	}
}

func TestDisabled(t *testing.T) {
	l := New()
	for i := 0; i < 100; i++ {
		if l.Check("ip", 0, 1) != 0 {
			t.Fatal("limit 0 must disable the check")
		}
	}
}

func TestEvictsOldWindows(t *testing.T) {
	l := New()
	for i := 0; i < maxKeys; i++ {
		l.Check(strconv.Itoa(i), 1, 0)
	}
	l.Check("new", 1, 60)
	if len(l.windows) != 1 {
		t.Fatalf("%d keys kept, want 1", len(l.windows))
	}
}
