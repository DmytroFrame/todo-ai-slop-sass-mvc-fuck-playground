package db

import "testing"

func TestExpand(t *testing.T) {
	cases := []struct{ in, pg, sqlite string }{
		{"SELECT @NOW", "SELECT now()", "SELECT strftime('%Y-%m-%d %H:%M:%f', 'now')"},
		{"@TS(created_at)",
			`to_char((created_at) AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"')`,
			"strftime('%Y-%m-%dT%H:%M:%SZ', created_at)"},
		{"@TS(@PLUS(s.last_used_at, '365 days'))",
			`to_char((((s.last_used_at) + interval '365 days')) AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"')`,
			"strftime('%Y-%m-%dT%H:%M:%SZ', strftime('%Y-%m-%d %H:%M:%f', s.last_used_at, '+365 days'))"},
		{"x > @AGO('60 seconds')", "x > (now() - interval '60 seconds')", "x > strftime('%Y-%m-%d %H:%M:%f', 'now', '-60 seconds')"},
		{"@IN_SECS($4)", "(now() + make_interval(secs => ($4)::int))", "strftime('%Y-%m-%d %H:%M:%f', 'now', '+' || ($4) || ' seconds')"},
		{"@SECS_UNTIL(x)", "CEIL(EXTRACT(EPOCH FROM ((x) - now())))::int",
			"CAST((julianday(x) - julianday('now')) * 86400.0 + 0.999 AS INTEGER)"},
		{"title @ILIKE($2)", "title ILIKE $2", `title LIKE $2 ESCAPE '\'`},
		{"WHERE id = $1 @FOR_UPDATE", "WHERE id = $1 FOR UPDATE", "WHERE id = $1 "},
		{"@FOR_UPDATE_OF(u)", "FOR UPDATE OF u", ""},
		{"@INT($1) = 0", "($1)::bigint = 0", "CAST($1 AS INTEGER) = 0"},
		{"@BOOL($6)", "($6)::boolean", "CAST($6 AS INTEGER)"},
		{"@DATE($5)", "($5)::date", "$5"},
		{"@DATE_TEXT(due_date)", "to_char(due_date, 'YYYY-MM-DD')", "due_date"},
		// String literals are copied verbatim, markers inside them too.
		{"SELECT '@NOW', email FROM users WHERE x = 'it''s'", "SELECT '@NOW', email FROM users WHERE x = 'it''s'",
			"SELECT '@NOW', email FROM users WHERE x = 'it''s'"},
		// Lowercase after @ is not a marker.
		{"a @b", "a @b", "a @b"},
		{"@TS(f(a, b))", `to_char((f(a, b)) AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"')`, "strftime('%Y-%m-%dT%H:%M:%SZ', f(a, b))"},
	}
	for _, c := range cases {
		for engine, want := range map[Engine]string{Postgres: c.pg, SQLite: c.sqlite} {
			got, err := Expand(c.in, engine)
			if err != nil {
				t.Fatalf("Expand(%q, %s): %v", c.in, engine, err)
			}
			if got != want {
				t.Errorf("Expand(%q, %s)\n got %q\nwant %q", c.in, engine, got, want)
			}
		}
	}
}

func TestExpandErrors(t *testing.T) {
	for _, in := range []string{"@NOPE", "@NOW(x)", "@TS(a, b)", "@TS(unterminated"} {
		if _, err := Expand(in, Postgres); err == nil {
			t.Errorf("Expand(%q): want an error", in)
		}
	}
}
