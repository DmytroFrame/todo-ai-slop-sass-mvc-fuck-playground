// Package config reads the environment (spec/README.md §8). Every problem is
// reported at once.
package config

import (
	"fmt"
	"os"
	"runtime"
	"strconv"
	"strings"
	"time"
)

// Argon2 holds the password hashing cost.
type Argon2 struct {
	MemoryKiB   uint32
	Iterations  uint32
	Parallelism uint8
}

// Config is the whole configuration.
type Config struct {
	Debug           bool
	Host            string
	Port            int
	DatabaseURL     string
	DatabaseReadURL string
	ReadAfterWrite  time.Duration
	// Workers has no thread pool to size in Go (goroutines; GOMAXPROCS sets the
	// threads): it is the default of DBPoolSize, like in the other backends.
	Workers         int
	DBPoolSize      int
	JWTSecret       string
	AccessTokenTTL  int64
	Argon2          Argon2
	HashConcurrency int
	CookieSecure    bool
	AppURL          string
	SiteName        string
	EmailBackend    string // console | smtp
	SMTPURL         string
	SMTPUser        string
	SMTPPassword    string
	SMTPTLS         bool
	EmailFrom       string
	AuthRateLimit   int
	TrustProxy      bool
	CORSAllowOrigin string
	MaxBodyBytes    int
	IdleTimeout     time.Duration
	LogLevel        string
	ServerTiming    bool
}

// Error lists every configuration problem.
type Error struct{ Problems []string }

func (e *Error) Error() string { return strings.Join(e.Problems, "; ") }

// Load reads the configuration from getenv (os.Getenv when nil).
func Load(getenv func(string) string) (*Config, error) {
	if getenv == nil {
		getenv = os.Getenv
	}
	var problems []string
	str := func(name string) string { return getenv(name) }
	boolean := func(name string, fallback bool) bool {
		switch strings.ToLower(str(name)) {
		case "":
			return fallback
		case "1", "true", "yes", "on":
			return true
		case "0", "false", "no", "off":
			return false
		}
		problems = append(problems, name+" must be a boolean (1/0, true/false)")
		return fallback
	}
	integer := func(name string, fallback, lo, hi int) int {
		v := str(name)
		if v == "" {
			return fallback
		}
		n, err := strconv.Atoi(v)
		if err != nil || n < lo || n > hi {
			problems = append(problems, fmt.Sprintf("%s must be an integer in [%d, %d]", name, lo, hi))
			return fallback
		}
		return n
	}
	or := func(v, fallback string) string {
		if v == "" {
			return fallback
		}
		return v
	}

	debug := boolean("DEBUG", false)
	secret := str("JWT_SECRET")
	switch {
	case secret == "" && debug:
		secret = "dev-insecure-jwt-secret-change-me-please-0123456789"
	case secret == "":
		problems = append(problems, "JWT_SECRET must be set when DEBUG is off")
	case len([]rune(secret)) < 32:
		problems = append(problems, "JWT_SECRET must be at least 32 characters")
	}

	emailBackend := or(str("EMAIL_BACKEND"), "console")
	if emailBackend != "console" && emailBackend != "smtp" {
		problems = append(problems, "EMAIL_BACKEND must be 'console' or 'smtp'")
	}
	smtpURL := str("SMTP_URL")
	if emailBackend == "smtp" && smtpURL == "" {
		problems = append(problems, "SMTP_URL is required when EMAIL_BACKEND=smtp")
	}

	dbURL := or(str("DATABASE_URL"), "postgresql://taskly:taskly@localhost:5432/taskly_go")
	if !strings.HasPrefix(dbURL, "postgres") && !strings.HasPrefix(dbURL, "sqlite:///") {
		problems = append(problems, "DATABASE_URL must start with postgresql:// or sqlite:///")
	}
	readURL := str("DATABASE_READ_URL")
	if readURL != "" && !(strings.HasPrefix(dbURL, "postgres") && strings.HasPrefix(readURL, "postgres")) {
		problems = append(problems, "DATABASE_READ_URL needs PostgreSQL for both URLs")
	}

	workers := integer("WORKERS", 16, 1, 4096)
	c := &Config{
		Debug:           debug,
		Host:            or(str("HOST"), "0.0.0.0"),
		Port:            integer("PORT", 8080, 1, 65535),
		DatabaseURL:     dbURL,
		DatabaseReadURL: readURL,
		ReadAfterWrite:  time.Duration(integer("READ_AFTER_WRITE_SECONDS", 2, 0, 3600)) * time.Second,
		Workers:         workers,
		DBPoolSize:      integer("DB_POOL_SIZE", workers, 1, 1024),
		JWTSecret:       secret,
		AccessTokenTTL:  int64(integer("ACCESS_TOKEN_TTL", 900, 30, 24*3600)),
		Argon2: Argon2{
			MemoryKiB:   uint32(integer("ARGON2_MEMORY_KIB", 19456, 8, 4*1024*1024)),
			Iterations:  uint32(integer("ARGON2_ITERATIONS", 2, 1, 100)),
			Parallelism: uint8(integer("ARGON2_PARALLELISM", 1, 1, 64)),
		},
		HashConcurrency: integer("HASH_CONCURRENCY", runtime.GOMAXPROCS(0), 1, 1024),
		CookieSecure:    boolean("COOKIE_SECURE", !debug),
		AppURL:          strings.TrimRight(or(str("APP_URL"), "http://localhost:3000"), "/"),
		SiteName:        or(str("SITE_NAME"), "Taskly"),
		EmailBackend:    emailBackend,
		SMTPURL:         smtpURL,
		SMTPUser:        str("SMTP_USER"),
		SMTPPassword:    str("SMTP_PASSWORD"),
		SMTPTLS:         boolean("SMTP_TLS", true),
		EmailFrom:       or(str("EMAIL_FROM"), "noreply@localhost"),
		AuthRateLimit:   integer("AUTH_RATE_LIMIT", 30, 0, 100_000),
		TrustProxy:      boolean("TRUST_PROXY", false),
		CORSAllowOrigin: str("CORS_ALLOW_ORIGIN"),
		MaxBodyBytes:    integer("MAX_BODY_BYTES", 1024*1024, 1024, 64*1024*1024),
		IdleTimeout:     time.Duration(integer("IDLE_TIMEOUT", 10, 1, 3600)) * time.Second,
		LogLevel:        strings.ToLower(or(str("LOG_LEVEL"), "info")),
		ServerTiming:    boolean("SERVER_TIMING", false),
	}
	if len(problems) > 0 {
		return nil, &Error{Problems: problems}
	}
	return c, nil
}
