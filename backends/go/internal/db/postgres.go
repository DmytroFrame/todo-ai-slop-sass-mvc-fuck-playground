package db

import (
	"context"
	"errors"
	"fmt"
	"sync"
	"time"

	"github.com/jackc/pgx/v5"
	"github.com/jackc/pgx/v5/pgconn"
	"github.com/jackc/pgx/v5/pgxpool"

	"taskly/backends/go/internal/reqctx"
)

// PgDB is a pgx pool. Every call acquires a connection explicitly, so the wait
// for one is measured (Server-Timing `pool`) apart from the query itself (`db`).
type PgDB struct {
	pool *pgxpool.Pool
}

var pgSQL sync.Map // marker SQL → expanded SQL

func pgExpand(sql string) string {
	if s, ok := pgSQL.Load(sql); ok {
		return s.(string)
	}
	s := MustExpand(sql, Postgres)
	pgSQL.Store(sql, s)
	return s
}

// OpenPostgres opens a pool of at most poolSize connections. Statements are prepared
// and cached per connection (PgBouncer needs max_prepared_statements > 0).
func OpenPostgres(ctx context.Context, url string, poolSize int) (*PgDB, error) {
	cfg, err := pgxpool.ParseConfig(url)
	if err != nil {
		return nil, fmt.Errorf("DATABASE_URL: %w", err)
	}
	cfg.MaxConns = int32(poolSize)
	cfg.MinConns = 0
	cfg.MaxConnIdleTime = time.Minute
	// TimeZone is a startup parameter PgBouncer passes on; the servers default to UTC too.
	cfg.ConnConfig.RuntimeParams["timezone"] = "UTC"
	pool, err := pgxpool.NewWithConfig(ctx, cfg)
	if err != nil {
		return nil, err
	}
	return &PgDB{pool: pool}, nil
}

func (p *PgDB) Engine() Engine { return Postgres }

func (p *PgDB) acquire(ctx context.Context) (*pgxpool.Conn, error) {
	if reqctx.From(ctx) == nil {
		return p.pool.Acquire(ctx)
	}
	started := time.Now()
	conn, err := p.pool.Acquire(ctx)
	reqctx.AddPool(ctx, time.Since(started))
	return conn, err
}

type pgRow struct {
	p    *PgDB
	ctx  context.Context
	sql  string
	args []any
}

func (r *pgRow) Scan(dest ...any) error {
	conn, err := r.p.acquire(r.ctx)
	if err != nil {
		return err
	}
	defer conn.Release()
	return pgRowScan(r.ctx, conn, r.sql, r.args, dest)
}

type pgQuerier interface {
	QueryRow(ctx context.Context, sql string, args ...any) pgx.Row
	Query(ctx context.Context, sql string, args ...any) (pgx.Rows, error)
	Exec(ctx context.Context, sql string, args ...any) (pgconn.CommandTag, error)
}

func pgRowScan(ctx context.Context, q pgQuerier, sql string, args, dest []any) error {
	err := timed(ctx, func() error { return q.QueryRow(ctx, pgExpand(sql), args...).Scan(dest...) })
	if errors.Is(err, pgx.ErrNoRows) {
		return ErrNoRows
	}
	return err
}

func pgQuery(ctx context.Context, q pgQuerier, sql string, args []any, each func(Scanner) error) error {
	return timed(ctx, func() error {
		rows, err := q.Query(ctx, pgExpand(sql), args...)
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

func pgExec(ctx context.Context, q pgQuerier, sql string, args []any) (int64, error) {
	var n int64
	err := timed(ctx, func() error {
		tag, err := q.Exec(ctx, pgExpand(sql), args...)
		n = tag.RowsAffected()
		return err
	})
	return n, err
}

func (p *PgDB) QueryRow(ctx context.Context, sql string, args ...any) Row {
	return &pgRow{p: p, ctx: ctx, sql: sql, args: args}
}

func (p *PgDB) Query(ctx context.Context, sql string, args []any, each func(Scanner) error) error {
	conn, err := p.acquire(ctx)
	if err != nil {
		return err
	}
	defer conn.Release()
	return pgQuery(ctx, conn, sql, args, each)
}

func (p *PgDB) Exec(ctx context.Context, sql string, args ...any) (int64, error) {
	conn, err := p.acquire(ctx)
	if err != nil {
		return 0, err
	}
	defer conn.Release()
	return pgExec(ctx, conn, sql, args)
}

func (p *PgDB) Tx(ctx context.Context, fn func(Tx) error) error {
	conn, err := p.acquire(ctx)
	if err != nil {
		return err
	}
	defer conn.Release()
	var tx pgx.Tx
	if err := timed(ctx, func() (err error) { tx, err = conn.Begin(ctx); return }); err != nil {
		return err
	}
	if err := fn(&pgTx{tx: tx}); err != nil {
		// Rollback on a background context: the request's may be the reason we fail.
		_ = timed(ctx, func() error { return tx.Rollback(context.WithoutCancel(ctx)) })
		return err
	}
	return timed(ctx, func() error { return tx.Commit(ctx) })
}

func (p *PgDB) Ping(ctx context.Context) error {
	var one int64
	return p.QueryRow(ctx, "SELECT 1").Scan(&one)
}

func (p *PgDB) Close() { p.pool.Close() }

type pgTx struct{ tx pgx.Tx }

func (t *pgTx) Engine() Engine { return Postgres }

type pgTxRow struct {
	t    *pgTx
	ctx  context.Context
	sql  string
	args []any
}

func (r *pgTxRow) Scan(dest ...any) error { return pgRowScan(r.ctx, r.t.tx, r.sql, r.args, dest) }

func (t *pgTx) QueryRow(ctx context.Context, sql string, args ...any) Row {
	return &pgTxRow{t: t, ctx: ctx, sql: sql, args: args}
}

func (t *pgTx) Query(ctx context.Context, sql string, args []any, each func(Scanner) error) error {
	return pgQuery(ctx, t.tx, sql, args, each)
}

func (t *pgTx) Exec(ctx context.Context, sql string, args ...any) (int64, error) {
	return pgExec(ctx, t.tx, sql, args)
}

// Script uses the simple query protocol (no arguments), which runs several statements.
func (t *pgTx) Script(ctx context.Context, sql string) error {
	return timed(ctx, func() error { _, err := t.tx.Exec(ctx, sql); return err })
}

// IsUniqueViolation reports a unique constraint violation on either engine.
func IsUniqueViolation(err error) bool {
	var pgErr *pgconn.PgError
	if errors.As(err, &pgErr) {
		return pgErr.Code == "23505"
	}
	return isSQLiteUnique(err)
}
