// Package server is the HTTP application: the modules' routes on Fiber, behind a
// fasthttp server whose handler applies the cross-cutting rules of spec/README.md §6
// first: protocol checks (header size, chunked bodies, body limit), 404/405 with
// Allow, trailing slashes, security headers, CORS, Server-Timing and the request log.
//
// The server is a plain fasthttp.Server around app.Handler() rather than
// app.Listen: Fiber's own server error handler replays the middleware chain for
// requests that failed to parse, and the protocol answers (431, 413, 501) are
// simpler and exact when this package owns them.
package server

import (
	"bytes"
	"context"
	"errors"
	"fmt"
	"io"
	"log/slog"
	"net"
	"regexp"
	"strconv"
	"strings"
	"time"

	"github.com/gofiber/fiber/v3"
	"github.com/valyala/fasthttp"

	"taskly/backends/go/internal/api"
	"taskly/backends/go/internal/app"
	"taskly/backends/go/internal/reqctx"
)

const (
	// MaxHeaderBytes bounds the request line and headers (fasthttp's read buffer).
	maxHeaderBytes = 16 * 1024
	maxHeaders     = 64
	// A rejected body up to this size is read first, so the client gets our 413
	// instead of a reset connection.
	drainLimit = 8 * 1024 * 1024
	// oversize marks, from HeaderReceived, a request whose body is beyond the drain
	// limit; a client-sent header of that name is removed first.
	oversize = "X-Taskly-Internal-Oversize"
)

type pathMethods struct {
	pattern *regexp.Regexp
	literal bool
	methods []string // in registration order, HEAD after GET
	allow   string
}

// Server serves the API.
type Server struct {
	c      *app.Container
	log    *slog.Logger
	fiber  *fiber.App
	inner  fasthttp.RequestHandler
	paths  []*pathMethods
	http   *fasthttp.Server
	origin string
}

// New registers the routes on a Fiber app and prepares the server.
func New(c *app.Container, routes []app.Route) *Server {
	s := &Server{c: c, log: c.Log, origin: c.Config.CORSAllowOrigin}
	s.fiber = fiber.New(fiber.Config{
		ErrorHandler:  s.handleError,
		CaseSensitive: true,
		BodyLimit:     c.Config.MaxBodyBytes,
	})
	byPath := map[string]*pathMethods{}
	var order []string
	for _, r := range routes {
		s.fiber.Add([]string{r.Method}, r.Path, api.H(r.Handler))
		p := byPath[r.Path]
		if p == nil {
			p = &pathMethods{pattern: routePattern(r.Path), literal: !strings.Contains(r.Path, ":")}
			byPath[r.Path] = p
			order = append(order, r.Path)
		}
		p.methods = append(p.methods, r.Method)
		if r.Method == fiber.MethodGet {
			p.methods = append(p.methods, fiber.MethodHead)
		}
	}
	// Literal paths first, so /todos/clear-completed is not taken for /todos/:id.
	for _, literal := range []bool{true, false} {
		for _, path := range order {
			if p := byPath[path]; p.literal == literal {
				p.allow = strings.Join(p.methods, ", ")
				s.paths = append(s.paths, p)
			}
		}
	}
	s.inner = s.fiber.Handler()

	cfg := c.Config
	s.http = &fasthttp.Server{
		Handler:                      s.handle,
		HeaderReceived:               s.headerReceived,
		ErrorHandler:                 s.protocolError,
		ReadBufferSize:               maxHeaderBytes,
		MaxRequestBodySize:           cfg.MaxBodyBytes,
		StreamRequestBody:            true, // the handler sees the headers first (413, 501)
		DisablePreParseMultipartForm: true,
		ReadTimeout:                  30 * time.Second,
		WriteTimeout:                 30 * time.Second,
		IdleTimeout:                  cfg.IdleTimeout,
		NoDefaultServerHeader:        true,
		NoDefaultContentType:         true,
		CloseOnShutdown:              true,
		Logger:                       quietLogger{},
	}
	return s
}

var param = regexp.MustCompile(`:[A-Za-z_]+`)

func routePattern(path string) *regexp.Regexp {
	parts := param.Split(path, -1)
	for i := range parts {
		parts[i] = regexp.QuoteMeta(parts[i])
	}
	return regexp.MustCompile("^" + strings.Join(parts, "[^/]+") + "$")
}

func (s *Server) lookup(path string) *pathMethods {
	for _, p := range s.paths {
		if p.pattern.MatchString(path) {
			return p
		}
	}
	return nil
}

// Serve listens on the configured address until Shutdown.
func (s *Server) Serve(ln net.Listener) error { return s.http.Serve(ln) }

// Shutdown stops accepting connections and waits for in-flight requests.
func (s *Server) Shutdown(ctx context.Context) error {
	return s.http.ShutdownWithContext(ctx)
}

// Handler is the whole application, for tests.
func (s *Server) Handler() fasthttp.RequestHandler { return s.handle }

func writeError(fctx *fasthttp.RequestCtx, e *api.Error) {
	resp := &fctx.Response
	resp.ResetBody()
	resp.SetStatusCode(e.Status)
	resp.Header.SetContentType("application/json")
	for _, h := range e.Headers {
		resp.Header.Add(h[0], h[1])
	}
	if e.Close {
		fctx.SetConnectionClose()
	}
	resp.SetBodyRaw(e.Body())
}

func protocol(status int, message string) *api.Error {
	e := api.NewError(status, message)
	e.Close = true
	return e
}

// protocolError answers requests fasthttp could not read.
func (s *Server) protocolError(fctx *fasthttp.RequestCtx, err error) {
	var small *fasthttp.ErrSmallBuffer
	var netErr net.Error
	msg := err.Error()
	switch {
	case errors.As(err, &small):
		drainHeaders(fctx.Conn())
		writeError(fctx, protocol(431, "Request headers too large."))
	case errors.Is(err, fasthttp.ErrBodyTooLarge):
		writeError(fctx, protocol(413, "Request body too large."))
	case strings.Contains(msg, "unsupported transfer-encoding"), strings.Contains(msg, "unsupported http request method"):
		writeError(fctx, protocol(501, "Not implemented."))
	case errors.As(err, &netErr) && netErr.Timeout(), errors.Is(err, fasthttp.ErrTimeout):
		writeError(fctx, protocol(408, "Request timeout."))
	default:
		writeError(fctx, protocol(400, "Bad request."))
	}
	s.addCommonHeaders(fctx)
}

// drainHeaders reads what is left of an oversized header block before the server
// answers and closes: closing a socket with unread data resets the connection, and
// the client would never see the 431. Bounded in time and size.
func drainHeaders(conn net.Conn) {
	if conn == nil {
		return
	}
	_ = conn.SetReadDeadline(time.Now().Add(200 * time.Millisecond))
	defer conn.SetReadDeadline(time.Time{})
	buf := make([]byte, 16*1024)
	var tail []byte
	for total := 0; total < 1<<20; {
		n, err := conn.Read(buf)
		total += n
		tail = append(tail, buf[:n]...)
		if bytes.Contains(tail, []byte("\r\n\r\n")) || err != nil {
			return
		}
		if len(tail) > 3 {
			tail = append(tail[:0], tail[len(tail)-3:]...)
		}
	}
}

// headerReceived runs before fasthttp reads the body. Even when it streams bodies,
// fasthttp first reads up to 8 KiB of one: a request announcing a body too large to
// drain gets its length zeroed instead (nothing is read) and is answered 413, closing
// the connection.
func (s *Server) headerReceived(h *fasthttp.RequestHeader) fasthttp.RequestConfig {
	h.Del(oversize)
	if h.ContentLength() > s.c.Config.MaxBodyBytes+drainLimit {
		h.SetContentLength(0)
		h.Set(oversize, "1")
	}
	return fasthttp.RequestConfig{}
}

// readBody checks the framing and reads the body (the server streams it, so this
// runs before the body is read). It returns an error response, or nil.
func (s *Server) readBody(fctx *fasthttp.RequestCtx) *api.Error {
	req := &fctx.Request
	if req.Header.Len() > maxHeaders {
		return protocol(431, "Request headers too large.")
	}
	if len(req.Header.Peek(oversize)) > 0 {
		return protocol(413, "Request body too large.")
	}
	length := req.Header.ContentLength()
	if length == -1 || len(req.Header.Peek(fasthttp.HeaderTransferEncoding)) > 0 {
		return protocol(501, "Chunked request bodies are not supported.")
	}
	if length > s.c.Config.MaxBodyBytes {
		if length <= s.c.Config.MaxBodyBytes+drainLimit && req.IsBodyStream() {
			_, _ = io.CopyN(io.Discard, req.BodyStream(), int64(length))
		}
		return protocol(413, "Request body too large.")
	}
	if length > 0 && req.IsBodyStream() {
		body := make([]byte, length)
		if _, err := io.ReadFull(req.BodyStream(), body); err != nil {
			return protocol(400, "Incomplete request body.")
		}
		req.SetBodyRaw(body)
	}
	return nil
}

func (s *Server) clientIP(fctx *fasthttp.RequestCtx) string {
	if s.c.Config.TrustProxy {
		if fwd := fctx.Request.Header.Peek("X-Forwarded-For"); len(fwd) > 0 {
			first, _, _ := strings.Cut(string(fwd), ",")
			if ip := strings.TrimSpace(first); ip != "" && len(ip) < 64 {
				return ip
			}
		}
	}
	if addr, ok := fctx.RemoteAddr().(*net.TCPAddr); ok {
		return addr.IP.String()
	}
	return fctx.RemoteIP().String()
}

func (s *Server) handle(fctx *fasthttp.RequestCtx) {
	started := time.Now()
	method := string(fctx.Method())
	st := reqctx.New(context.Background(), method == fiber.MethodGet || method == fiber.MethodHead)
	st.IP = s.clientIP(fctx)
	fctx.SetUserValue(api.StateKey, st)

	path := string(fctx.Path())
	if len(path) > 1 && strings.HasSuffix(path, "/") {
		path = strings.TrimRight(path, "/")
		if path == "" {
			path = "/"
		}
		fctx.URI().SetPath(path) // Fiber routes on the path without the slash
	}

	if e, run := s.route(fctx, method, path); e != nil {
		writeError(fctx, e)
	} else if run {
		s.inner(fctx)
	}

	s.addCommonHeaders(fctx)
	total := time.Since(started)
	if s.c.Config.ServerTiming {
		fctx.Response.Header.Set("Server-Timing", serverTiming(st, total))
	}
	if s.log.Enabled(st, slog.LevelInfo) {
		s.log.Info(fmt.Sprintf("%s %s %s %d %.1fms", st.IP, method, path, fctx.Response.StatusCode(),
			float64(total.Microseconds())/1000))
	}
}

// route applies the checks that come before the handler: an error response, or
// whether to run the handler (not for a bare OPTIONS, answered here).
func (s *Server) route(fctx *fasthttp.RequestCtx, method, path string) (*api.Error, bool) {
	if e := s.readBody(fctx); e != nil {
		return e, false
	}
	p := s.lookup(path)
	if method == fiber.MethodOptions && p != nil {
		fctx.Response.SetStatusCode(204) // CORS headers are added afterwards
		return nil, false
	}
	if p == nil || method == fiber.MethodOptions {
		return api.NotFound(), false // a preflight on an unknown path, too
	}
	for _, m := range p.methods {
		if m == method {
			return nil, true
		}
	}
	return api.NewError(405, "Method not allowed.").Header("Allow", p.allow), false
}

func (s *Server) addCommonHeaders(fctx *fasthttp.RequestCtx) {
	h := &fctx.Response.Header
	h.Set("X-Content-Type-Options", "nosniff")
	h.Set("Cache-Control", "no-store")
	if s.origin == "" {
		return
	}
	origin := string(fctx.Request.Header.Peek("Origin"))
	if origin != "" && (s.origin == "*" || s.origin == origin) {
		if s.origin == "*" {
			h.Set("Access-Control-Allow-Origin", "*")
		} else {
			h.Set("Access-Control-Allow-Origin", origin)
		}
		h.Set("Vary", "Origin")
		h.Set("Access-Control-Allow-Headers", "Authorization, Content-Type")
		h.Set("Access-Control-Allow-Methods", "GET, POST, PUT, PATCH, DELETE, OPTIONS")
		h.Set("Access-Control-Max-Age", "600")
	}
}

func ms(d time.Duration) string { return strconv.FormatFloat(float64(d.Nanoseconds())/1e6, 'f', 3, 64) }

func serverTiming(st *reqctx.State, total time.Duration) string {
	db, pool, hash, queries := st.Timings()
	rest := max(0, total-db-pool-hash)
	return "db;dur=" + ms(db) + ";desc=\"" + strconv.FormatInt(queries, 10) + " queries\", pool;dur=" + ms(pool) +
		", hash;dur=" + ms(hash) + ", app;dur=" + ms(rest) + ", total;dur=" + ms(total)
}

// handleError renders a handler's error; anything but an *api.Error is a 500.
func (s *Server) handleError(c fiber.Ctx, err error) error {
	var e *api.Error
	var fe *fiber.Error
	switch {
	case errors.As(err, &e):
	case errors.As(err, &fe) && fe.Code == 404:
		e = api.NotFound()
	case errors.As(err, &fe) && fe.Code < 500:
		e = api.NewError(fe.Code, fe.Message)
	default:
		s.log.Error("unhandled error", "method", c.Method(), "path", c.Path(), "err", err)
		e = api.Internal()
	}
	writeError(c.RequestCtx(), e)
	return nil
}

type quietLogger struct{}

func (quietLogger) Printf(string, ...any) {}
