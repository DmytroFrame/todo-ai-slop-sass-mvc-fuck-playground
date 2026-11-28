package api

import (
	"context"
	"encoding/json"
	"strconv"
	"strings"

	"github.com/gofiber/fiber/v3"

	"taskly/backends/go/internal/reqctx"
)

// StateKey is where the server keeps the *reqctx.State on the fasthttp context.
type stateKey struct{}

// StateKey identifies the request state among fasthttp user values.
var StateKey any = stateKey{}

// Req is what a module's handler receives: the Fiber context, the request state and
// the client address. The body is parsed only when a handler asks for it.
type Req struct {
	C     fiber.Ctx
	State *reqctx.State
	body  *Body
}

// Handler is a module's request handler.
type Handler func(*Req) error

// H adapts a Handler to Fiber.
func H(fn Handler) fiber.Handler {
	return func(c fiber.Ctx) error {
		st, _ := c.RequestCtx().UserValue(StateKey).(*reqctx.State)
		if st == nil { // not through the server wrapper (tests)
			st = reqctx.New(context.Background(), c.Method() == fiber.MethodGet || c.Method() == fiber.MethodHead)
		}
		return fn(&Req{C: c, State: st})
	}
}

// Ctx is the context for database calls: the request state.
func (r *Req) Ctx() context.Context { return r.State }

// Body parses the JSON body once.
func (r *Req) Body() (*Body, error) {
	if r.body == nil {
		b, err := ParseBody(r.C.Request().Body(), string(r.C.Request().Header.ContentType()))
		if err != nil {
			return nil, err
		}
		r.body = b
	}
	return r.body, nil
}

// Fields parses the body and rejects keys outside allowed.
func (r *Req) Fields(allowed ...string) (*Body, error) {
	b, err := r.Body()
	if err != nil {
		return nil, err
	}
	if err := b.Allow(allowed...); err != nil {
		return nil, err
	}
	return b, nil
}

// Header returns a request header ("" when absent).
func (r *Req) Header(name string) string { return string(r.C.Request().Header.Peek(name)) }

// HasHeader reports whether the header is present and not empty.
func (r *Req) HasHeader(name string) bool { return len(r.C.Request().Header.Peek(name)) > 0 }

// Query returns a query parameter and whether it is present.
func (r *Req) Query(name string) (string, bool) {
	args := r.C.Request().URI().QueryArgs()
	if !args.Has(name) {
		return "", false
	}
	return string(args.Peek(name)), true
}

// Param returns a path parameter.
func (r *Req) Param(name string) string { return strings.Clone(r.C.Params(name)) }

// IP is the client address (X-Forwarded-For with TRUST_PROXY).
func (r *Req) IP() string { return r.State.IP }

// UserAgent is the User-Agent header, at most 255 code points.
func (r *Req) UserAgent() string {
	ua := r.Header("User-Agent")
	if len(ua) > 255 {
		runes := []rune(ua)
		if len(runes) > 255 {
			ua = string(runes[:255])
		}
	}
	return ua
}

// JSON sends v with status.
func (r *Req) JSON(status int, v any) error {
	out, err := json.Marshal(v)
	if err != nil {
		return err
	}
	r.C.Response().Header.SetContentType("application/json")
	r.C.Status(status)
	return r.C.Send(out)
}

// NoContent sends 204.
func (r *Req) NoContent() error { return r.C.SendStatus(204) }

// AddCookie adds a Set-Cookie header, verbatim.
func (r *Req) AddCookie(cookie string) { r.C.Response().Header.Add("Set-Cookie", cookie) }

// ParseID reads a positive integer path id; anything else is a 404.
func ParseID(raw string) (int64, error) {
	if raw == "" || len(raw) > 18 {
		return 0, NotFound()
	}
	for i := 0; i < len(raw); i++ {
		if raw[i] < '0' || raw[i] > '9' {
			return 0, NotFound()
		}
	}
	id, err := strconv.ParseInt(raw, 10, 64)
	if err != nil || id <= 0 {
		return 0, NotFound()
	}
	return id, nil
}

// LikePattern escapes LIKE metacharacters and wraps q in %…%: a plain substring match.
func LikePattern(q string) string {
	var b strings.Builder
	b.Grow(len(q) + 4)
	b.WriteByte('%')
	for i := 0; i < len(q); i++ {
		switch c := q[i]; c {
		case '%', '_', '\\':
			b.WriteByte('\\')
			b.WriteByte(c)
		default:
			b.WriteByte(c)
		}
	}
	b.WriteByte('%')
	return b.String()
}

func queryInt(r *Req, name string, fallback, lo, hi int64) (int64, error) {
	raw, ok := r.Query(name)
	if !ok {
		return fallback, nil
	}
	s := strings.TrimPrefix(raw, "-")
	valid := s != ""
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			valid = false
		}
	}
	if !valid {
		return 0, NewError(400, "limit and offset must be integers.")
	}
	n, err := strconv.ParseInt(raw, 10, 64)
	if err != nil { // out of range: clamp like an overlong number would be
		if raw[0] == '-' {
			n = lo
		} else {
			n = hi
		}
	}
	return min(hi, max(lo, n)), nil
}

// Paging reads limit (default 50, clamped to 1..100) and offset.
func Paging(r *Req) (limit, offset int64, err error) {
	if limit, err = queryInt(r, "limit", 50, 1, 100); err != nil {
		return
	}
	offset, err = queryInt(r, "offset", 0, 0, 1_000_000_000)
	return
}
