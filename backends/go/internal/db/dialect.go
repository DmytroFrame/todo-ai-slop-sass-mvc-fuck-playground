package db

// Portable SQL markers, expanded per engine — the same set as the C, Rust and
// TypeScript backends, so queries are written once:
//
//	@NOW                    current timestamp
//	@TS(x)                  render x as the API timestamp YYYY-MM-DDTHH:MM:SSZ
//	@PLUS(x, '365 days')    x + interval
//	@AGO('365 days')        now - interval
//	@IN_SECS($n)            now + $n seconds
//	@SECS_UNTIL(x)          whole seconds from now until x (rounded up)
//	@ILIKE(p)               case-insensitive LIKE p with backslash escapes
//	@FOR_UPDATE             row lock (PostgreSQL); SQLite locks the database instead
//	@FOR_UPDATE_OF(t)       same, for one table of a join
//	@INT(x) @BOOL(x)        casts of parameters
//	@DATE(x) @DATE_TEXT(x)  date parameter / date column as YYYY-MM-DD

import (
	"fmt"
	"strings"
)

// Engine is a database flavour.
type Engine string

const (
	Postgres Engine = "postgres"
	SQLite   Engine = "sqlite"
)

func unquote(arg string) string {
	arg = strings.TrimSpace(arg)
	if len(arg) >= 2 && arg[0] == '\'' && arg[len(arg)-1] == '\'' {
		return arg[1 : len(arg)-1]
	}
	return arg
}

func apply(engine Engine, name string, a []string) (string, error) {
	pg := engine == Postgres
	pick := func(p, s string) string {
		if pg {
			return p
		}
		return s
	}
	switch fmt.Sprintf("%s/%d", name, len(a)) {
	case "NOW/0":
		return pick("now()", "strftime('%Y-%m-%d %H:%M:%f', 'now')"), nil
	case "TS/1":
		return pick(
			`to_char((`+a[0]+`) AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"')`,
			"strftime('%Y-%m-%dT%H:%M:%SZ', "+a[0]+")"), nil
	case "PLUS/2":
		return pick(
			"(("+a[0]+") + interval '"+unquote(a[1])+"')",
			"strftime('%Y-%m-%d %H:%M:%f', "+a[0]+", '+"+unquote(a[1])+"')"), nil
	case "AGO/1":
		return pick(
			"(now() - interval '"+unquote(a[0])+"')",
			"strftime('%Y-%m-%d %H:%M:%f', 'now', '-"+unquote(a[0])+"')"), nil
	case "IN_SECS/1":
		return pick(
			"(now() + make_interval(secs => ("+a[0]+")::int))",
			"strftime('%Y-%m-%d %H:%M:%f', 'now', '+' || ("+a[0]+") || ' seconds')"), nil
	case "SECS_UNTIL/1":
		return pick(
			"CEIL(EXTRACT(EPOCH FROM (("+a[0]+") - now())))::int",
			"CAST((julianday("+a[0]+") - julianday('now')) * 86400.0 + 0.999 AS INTEGER)"), nil
	case "ILIKE/1":
		return pick("ILIKE "+a[0], "LIKE "+a[0]+` ESCAPE '\'`), nil
	case "FOR_UPDATE/0":
		return pick("FOR UPDATE", ""), nil
	case "FOR_UPDATE_OF/1":
		return pick("FOR UPDATE OF "+a[0], ""), nil
	case "INT/1":
		return pick("("+a[0]+")::bigint", "CAST("+a[0]+" AS INTEGER)"), nil
	case "BOOL/1":
		return pick("("+a[0]+")::boolean", "CAST("+a[0]+" AS INTEGER)"), nil
	case "DATE/1":
		return pick("("+a[0]+")::date", a[0]), nil
	case "DATE_TEXT/1":
		return pick("to_char("+a[0]+", 'YYYY-MM-DD')", a[0]), nil
	}
	return "", fmt.Errorf("sql: unknown marker @%s with %d argument(s)", name, len(a))
}

func isUpper(c byte) bool { return c >= 'A' && c <= 'Z' }

// Expand replaces the markers for engine. String literals are copied verbatim.
func Expand(sql string, engine Engine) (string, error) {
	var out strings.Builder
	out.Grow(len(sql) + 64)
	i := 0
	for i < len(sql) {
		ch := sql[i]
		switch {
		case ch == '\'':
			end := strings.IndexByte(sql[i+1:], '\'')
			stop := len(sql)
			if end >= 0 {
				stop = i + 1 + end + 1
			}
			out.WriteString(sql[i:stop])
			i = stop
		case ch == '@' && i+1 < len(sql) && isUpper(sql[i+1]):
			j := i + 1
			for j < len(sql) && (isUpper(sql[j]) || sql[j] == '_') {
				j++
			}
			name := sql[i+1 : j]
			var args []string
			if j < len(sql) && sql[j] == '(' {
				depth, quoted, start := 0, false, j+1
				closed := false
				for j = j + 1; j < len(sql); j++ {
					c := sql[j]
					switch {
					case c == '\'':
						quoted = !quoted
					case quoted:
					case c == '(':
						depth++
					case c == ',' && depth == 0:
						arg, err := Expand(sql[start:j], engine)
						if err != nil {
							return "", err
						}
						args = append(args, arg)
						start = j + 1
					case c == ')' && depth == 0:
						arg, err := Expand(sql[start:j], engine)
						if err != nil {
							return "", err
						}
						args = append(args, arg)
						closed = true
					case c == ')':
						depth--
					}
					if closed {
						break
					}
				}
				if !closed {
					return "", fmt.Errorf("sql: unterminated @%s(", name)
				}
				j++
			}
			s, err := apply(engine, name, args)
			if err != nil {
				return "", err
			}
			out.WriteString(s)
			i = j
		default:
			out.WriteByte(ch)
			i++
		}
	}
	return out.String(), nil
}

// MustExpand is Expand for the queries written in this program: a bad marker is a bug.
func MustExpand(sql string, engine Engine) string {
	s, err := Expand(sql, engine)
	if err != nil {
		panic(err)
	}
	return s
}
