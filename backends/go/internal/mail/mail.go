// Package mail sends outgoing email: printed to stderr (EMAIL_BACKEND=console, in
// the layout the conformance suite reads, spec/README.md §8) or sent over SMTP in
// the background.
package mail

import (
	"crypto/rand"
	"crypto/tls"
	"encoding/hex"
	"fmt"
	"io"
	"log/slog"
	"mime"
	"net"
	"net/smtp"
	"net/url"
	"strings"
	"sync"
	"time"

	"taskly/backends/go/internal/config"
)

// Mailer queues emails. Send returns at once; failures are logged.
type Mailer interface {
	Send(to, subject, body string)
	// Drain waits for queued emails (graceful shutdown).
	Drain()
}

// New returns the mailer EMAIL_BACKEND selects.
func New(cfg *config.Config, out io.Writer, log *slog.Logger) Mailer {
	if cfg.EmailBackend == "smtp" {
		return &SMTP{cfg: cfg, log: log, slots: make(chan struct{}, 4)}
	}
	return &Console{out: out}
}

// Console prints emails.
type Console struct {
	mu  sync.Mutex
	out io.Writer
}

func (c *Console) Send(to, subject, body string) {
	msg := "----- email -----\nTo: <" + to + ">\nSubject: " + subject + "\n\n" + body + "\n-----------------\n"
	c.mu.Lock()
	defer c.mu.Unlock()
	_, _ = io.WriteString(c.out, msg)
}

func (c *Console) Drain() {}

// SMTP delivers in background goroutines, at most four at a time.
type SMTP struct {
	cfg     *config.Config
	log     *slog.Logger
	slots   chan struct{}
	pending sync.WaitGroup
}

func (s *SMTP) Send(to, subject, body string) {
	s.pending.Go(func() {
		s.slots <- struct{}{}
		defer func() { <-s.slots }()
		if err := s.deliver(to, subject, body); err != nil {
			s.log.Error("mailer: sending failed", "to", to, "err", err)
			return
		}
		s.log.Info("mailer: sent email", "to", to)
	})
}

func (s *SMTP) Drain() { s.pending.Wait() }

func (s *SMTP) deliver(to, subject, body string) error {
	u, err := url.Parse(s.cfg.SMTPURL)
	if err != nil {
		return fmt.Errorf("SMTP_URL: %w", err)
	}
	implicitTLS := u.Scheme == "smtps"
	host, port := u.Hostname(), u.Port()
	if port == "" {
		port = "587"
		if implicitTLS {
			port = "465"
		}
	}
	addr := net.JoinHostPort(host, port)
	tlsConfig := &tls.Config{ServerName: host, MinVersion: tls.VersionTLS12}
	dialer := &net.Dialer{Timeout: 15 * time.Second}

	var conn net.Conn
	if implicitTLS {
		conn, err = tls.DialWithDialer(dialer, "tcp", addr, tlsConfig)
	} else {
		conn, err = dialer.Dial("tcp", addr)
	}
	if err != nil {
		return err
	}
	_ = conn.SetDeadline(time.Now().Add(60 * time.Second))
	c, err := smtp.NewClient(conn, host)
	if err != nil {
		conn.Close()
		return err
	}
	defer c.Close()
	if s.cfg.SMTPTLS && !implicitTLS {
		if ok, _ := c.Extension("STARTTLS"); !ok {
			return fmt.Errorf("server does not offer STARTTLS (set SMTP_TLS=0 to send in clear text)")
		}
		if err := c.StartTLS(tlsConfig); err != nil {
			return err
		}
	}
	if s.cfg.SMTPUser != "" {
		if err := c.Auth(plainAuth{user: s.cfg.SMTPUser, password: s.cfg.SMTPPassword}); err != nil {
			return err
		}
	}
	from := s.cfg.EmailFrom
	if err := c.Mail(addressOf(from)); err != nil {
		return err
	}
	if err := c.Rcpt(to); err != nil {
		return err
	}
	w, err := c.Data()
	if err != nil {
		return err
	}
	if _, err := io.WriteString(w, message(from, to, subject, body)); err != nil {
		return err
	}
	if err := w.Close(); err != nil {
		return err
	}
	return c.Quit()
}

// plainAuth is PLAIN without net/smtp's TLS check: SMTP_TLS=0 is the operator's choice.
type plainAuth struct{ user, password string }

func (a plainAuth) Start(*smtp.ServerInfo) (string, []byte, error) {
	return "PLAIN", []byte("\x00" + a.user + "\x00" + a.password), nil
}

func (a plainAuth) Next([]byte, bool) ([]byte, error) { return nil, nil }

func addressOf(from string) string {
	if i, j := strings.LastIndexByte(from, '<'), strings.LastIndexByte(from, '>'); i >= 0 && j > i {
		return from[i+1 : j]
	}
	return from
}

func message(from, to, subject, body string) string {
	var id [12]byte
	_, _ = rand.Read(id[:])
	domain := addressOf(from)
	if at := strings.LastIndexByte(domain, '@'); at >= 0 {
		domain = domain[at+1:]
	}
	headers := []string{
		"From: " + from,
		"To: " + to,
		"Subject: " + mime.QEncoding.Encode("utf-8", subject),
		"Date: " + time.Now().UTC().Format(time.RFC1123Z),
		"Message-ID: <" + hex.EncodeToString(id[:]) + "@" + domain + ">",
		"MIME-Version: 1.0",
		"Content-Type: text/plain; charset=utf-8",
		"Content-Transfer-Encoding: 8bit",
	}
	crlf := strings.ReplaceAll(strings.ReplaceAll(body, "\r\n", "\n"), "\n", "\r\n")
	return strings.Join(headers, "\r\n") + "\r\n\r\n" + crlf + "\r\n"
}
