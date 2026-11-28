package db

// Migration runner for spec/db/migrations/<engine>; protocol in spec/db/schema.md,
// "Migrations": a lock, checksums of applied files, all pending files in one transaction.

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
)

var migrationFile = regexp.MustCompile(`^(\d{4})_([a-z0-9_]+)\.sql$`)

// Migration is one file of spec/db/migrations/<engine>.
type Migration struct {
	Version  int
	Name     string
	SQL      string
	Checksum string // lowercase hex SHA-256 of the file's bytes
}

func (m Migration) String() string { return fmt.Sprintf("%04d_%s", m.Version, m.Name) }

// LoadMigrations reads <specDir>/db/migrations/<engine>, in version order.
func LoadMigrations(specDir string, engine Engine) ([]Migration, error) {
	dir := filepath.Join(specDir, "db", "migrations", string(engine))
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil, fmt.Errorf("migrations: %w (set TASKLY_SPEC_DIR to the repository's spec directory)", err)
	}
	var out []Migration
	for _, e := range entries {
		if e.IsDir() || !strings.HasSuffix(e.Name(), ".sql") {
			continue
		}
		m := migrationFile.FindStringSubmatch(e.Name())
		if m == nil {
			return nil, fmt.Errorf("bad migration file name: %s", e.Name())
		}
		data, err := os.ReadFile(filepath.Join(dir, e.Name()))
		if err != nil {
			return nil, err
		}
		version, _ := strconv.Atoi(m[1])
		sum := sha256.Sum256(data)
		out = append(out, Migration{Version: version, Name: m[2], SQL: string(data), Checksum: hex.EncodeToString(sum[:])})
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Version < out[j].Version })
	for i := 1; i < len(out); i++ {
		if out[i].Version == out[i-1].Version {
			return nil, fmt.Errorf("duplicate migration version %04d", out[i].Version)
		}
	}
	return out, nil
}

const (
	pgBookkeeping = `CREATE TABLE IF NOT EXISTS schema_migrations (
    version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,
    applied_at TIMESTAMPTZ NOT NULL DEFAULT now())`
	sqliteBookkeeping = `CREATE TABLE IF NOT EXISTS schema_migrations (
    version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,
    applied_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now')))`
)

// Migrate applies the pending migrations atomically and returns their names.
// Concurrent runners wait: PostgreSQL takes an advisory transaction lock, SQLite
// the write lock (BEGIN IMMEDIATE).
func Migrate(ctx context.Context, database Database, migrations []Migration) ([]string, error) {
	var applied []string
	err := database.Tx(ctx, func(tx Tx) error {
		bookkeeping := sqliteBookkeeping
		if database.Engine() == Postgres {
			if err := tx.Script(ctx, "SELECT pg_advisory_xact_lock(727274)"); err != nil {
				return err
			}
			bookkeeping = pgBookkeeping
		}
		if err := tx.Script(ctx, bookkeeping); err != nil {
			return err
		}
		for _, m := range migrations {
			var checksum string
			err := tx.QueryRow(ctx, "SELECT checksum FROM schema_migrations WHERE version = $1", int64(m.Version)).Scan(&checksum)
			switch {
			case err == nil:
				if checksum != m.Checksum {
					return fmt.Errorf("migration %s was edited after being applied (checksum mismatch)", m)
				}
				continue
			case err != ErrNoRows:
				return err
			}
			if err := tx.Script(ctx, m.SQL); err != nil {
				return fmt.Errorf("migration %s: %w", m, err)
			}
			if _, err := tx.Exec(ctx, "INSERT INTO schema_migrations (version, name, checksum) VALUES ($1, $2, $3)",
				int64(m.Version), m.Name, m.Checksum); err != nil {
				return err
			}
			applied = append(applied, m.String())
		}
		return nil
	})
	if err != nil {
		return nil, err
	}
	return applied, nil
}
