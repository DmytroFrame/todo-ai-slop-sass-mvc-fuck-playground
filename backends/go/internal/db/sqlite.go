package db

import (
	"context"
	"database/sql"
	"errors"
	"fmt"
	"strings"
	"sync"
	"time"

	"modernc.org/sqlite"
	sqlite3 "modernc.org/sqlite/lib"

	"taskly/backends/go/internal/reqctx"
)

// SQLite keeps two pools on one file. In WAL mode readers never block the writer,
// so read-only statements use a pool of connections, while writes and transactions
// use a single connection: they queue in Go instead of sleeping in SQLite's busy
// handler. Reads see every committed write at once (no lag, unlike a replica), so
// "authentication reads the primary" holds for both pools.
type SQLiteDB struct {
	writer  *sql.DB
	readers *sql.DB
	stmts   sync.Map // *sql.DB → marker SQL → *sql.Stmt
	expand  sync.Map // marker SQL → expanded SQL
}

// The PRAGMAs every connection needs. busy_timeout comes first, so switching to WAL
// waits for other processes; _txlock=immediate makes BeginTx take the write lock up front.
const sqlitePragmas = "_pragma=busy_timeout(10000)&_pragma=journal_mode(WAL)&_pragma=synchronous(NORMAL)" +
	"&_pragma=foreign_keys(1)&_pragma=journal_size_limit(67108864)&_txlock=immediate"

// OpenSQLite opens sqlite:///absolute/path.db.
func OpenSQLite(url string, poolSize int) (*SQLiteDB, error) {
	path := strings.TrimPrefix(url, "sqlite://")
	if path == "" || path[0] != '/' {
		return nil, fmt.Errorf("DATABASE_URL: sqlite:/// needs an absolute path")
	}
	dsn := path + "?" + sqlitePragmas
	writer, err := sql.Open("sqlite", dsn)
	if err != nil {
		return nil, err
	}
	writer.SetMaxOpenConns(1)
	writer.SetMaxIdleConns(1)
	writer.SetConnMaxIdleTime(0)
	if err := writer.Ping(); err != nil { // creates the file and switches it to WAL
		writer.Close()
		return nil, err
	}
	readers, err := sql.Open("sqlite", dsn)
	if err != nil {
		writer.Close()
		return nil, err
	}
	readers.SetMaxOpenConns(poolSize)
	readers.SetMaxIdleConns(poolSize)
	readers.SetConnMaxIdleTime(time.Minute)
	return &SQLiteDB{writer: writer, readers: readers}, nil
}

func (s *SQLiteDB) Engine() Engine { return SQLite }

func (s *SQLiteDB) sql(text string) string {
	if v, ok := s.expand.Load(text); ok {
		return v.(string)
	}
	v := MustExpand(text, SQLite)
	s.expand.Store(text, v)
	return v
}

// pool picks the readers for a statement that only reads.
func (s *SQLiteDB) pool(text string) *sql.DB {
	t := strings.TrimSpace(text)
	if len(t) >= 6 && strings.EqualFold(t[:6], "SELECT") {
		return s.readers
	}
	return s.writer
}

// stmt returns a prepared statement of pool for text, prepared once.
func (s *SQLiteDB) stmt(ctx context.Context, pool *sql.DB, text string) (*sql.Stmt, error) {
	cache, _ := s.stmts.LoadOrStore(pool, &sync.Map{})
	m := cache.(*sync.Map)
	if st, ok := m.Load(text); ok {
		return st.(*sql.Stmt), nil
	}
	st, err := pool.PrepareContext(ctx, s.sql(text))
	if err != nil {
		return nil, err
	}
	if prev, loaded := m.LoadOrStore(text, st); loaded {
		st.Close()
		return prev.(*sql.Stmt), nil
	}
	return st, nil
}

type sqliteRow struct {
	ctx  context.Context
	get  func() (*sql.Stmt, error)
	args []any
}

func (r *sqliteRow) Scan(dest ...any) error {
	st, err := r.get()
	if err != nil {
		return err
	}
	err = timed(r.ctx, func() error { return st.QueryRowContext(r.ctx, r.args...).Scan(dest...) })
	if errors.Is(err, sql.ErrNoRows) {
		return ErrNoRows
	}
	return err
}

func sqliteQuery(ctx context.Context, st *sql.Stmt, args []any, each func(Scanner) error) error {
	return timed(ctx, func() error {
		rows, err := st.QueryContext(ctx, args...)
		if err != nil {
			return err
		}
		defer rows.Close()
		for rows.Next() {
			if err := each(rows); err != nil {
				return err
			}
		}
		return rows.Err()
	})
}

func sqliteExec(ctx context.Context, st *sql.Stmt, args []any) (int64, error) {
	var n int64
	err := timed(ctx, func() error {
		res, err := st.ExecContext(ctx, args...)
		if err != nil {
			return err
		}
		n, err = res.RowsAffected()
		return err
	})
	return n, err
}

func (s *SQLiteDB) QueryRow(ctx context.Context, text string, args ...any) Row {
	return &sqliteRow{ctx: ctx, args: args, get: func() (*sql.Stmt, error) { return s.stmt(ctx, s.pool(text), text) }}
}

func (s *SQLiteDB) Query(ctx context.Context, text string, args []any, each func(Scanner) error) error {
	st, err := s.stmt(ctx, s.pool(text), text)
	if err != nil {
		return err
	}
	return sqliteQuery(ctx, st, args, each)
}

func (s *SQLiteDB) Exec(ctx context.Context, text string, args ...any) (int64, error) {
	st, err := s.stmt(ctx, s.writer, text)
	if err != nil {
		return 0, err
	}
	return sqliteExec(ctx, st, args)
}

// Tx runs on the writer connection with BEGIN IMMEDIATE; waiting for it counts as `pool`.
func (s *SQLiteDB) Tx(ctx context.Context, fn func(Tx) error) error {
	started := time.Now()
	tx, err := s.writer.BeginTx(ctx, nil)
	reqctx.AddPool(ctx, time.Since(started))
	if err != nil {
		return err
	}
	if err := fn(&sqliteTx{db: s, tx: tx}); err != nil {
		_ = tx.Rollback()
		return err
	}
	return timed(ctx, tx.Commit)
}

func (s *SQLiteDB) Ping(ctx context.Context) error {
	var one int64
	return s.QueryRow(ctx, "SELECT 1").Scan(&one)
}

func (s *SQLiteDB) Close() {
	s.readers.Close()
	s.writer.Close()
}

type sqliteTx struct {
	db *SQLiteDB
	tx *sql.Tx
}

func (t *sqliteTx) Engine() Engine { return SQLite }

// stmt runs on the transaction's connection, which is the writer's only one: a
// statement already prepared on the writer is reused, any other is prepared on the
// transaction (preparing on the pool would wait for the connection we hold).
func (t *sqliteTx) stmt(ctx context.Context, text string) (*sql.Stmt, error) {
	if cache, ok := t.db.stmts.Load(t.db.writer); ok {
		if st, ok := cache.(*sync.Map).Load(text); ok {
			return t.tx.StmtContext(ctx, st.(*sql.Stmt)), nil
		}
	}
	return t.tx.PrepareContext(ctx, t.db.sql(text))
}

func (t *sqliteTx) QueryRow(ctx context.Context, text string, args ...any) Row {
	return &sqliteRow{ctx: ctx, args: args, get: func() (*sql.Stmt, error) { return t.stmt(ctx, text) }}
}

func (t *sqliteTx) Query(ctx context.Context, text string, args []any, each func(Scanner) error) error {
	st, err := t.stmt(ctx, text)
	if err != nil {
		return err
	}
	return sqliteQuery(ctx, st, args, each)
}

func (t *sqliteTx) Exec(ctx context.Context, text string, args ...any) (int64, error) {
	st, err := t.stmt(ctx, text)
	if err != nil {
		return 0, err
	}
	return sqliteExec(ctx, st, args)
}

func (t *sqliteTx) Script(ctx context.Context, text string) error {
	return timed(ctx, func() error { _, err := t.tx.ExecContext(ctx, text); return err })
}

func isSQLiteUnique(err error) bool {
	var e *sqlite.Error
	if errors.As(err, &e) {
		return e.Code() == sqlite3.SQLITE_CONSTRAINT_UNIQUE || e.Code() == sqlite3.SQLITE_CONSTRAINT_PRIMARYKEY
	}
	return false
}
