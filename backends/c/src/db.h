#ifndef TASKLY_DB_H
#define TASKLY_DB_H

#include <stdbool.h>

/*
 * Database layer over PostgreSQL (libpq) and SQLite, chosen by DATABASE_URL.
 *
 * SQL is written once, in PostgreSQL syntax plus a few portable markers that
 * db_query() expands for the active engine (see sql_dialect.c):
 *
 *   @NOW                    current timestamp
 *   @TS(x)                  render x as the API timestamp YYYY-MM-DDTHH:MM:SSZ
 *   @PLUS(x, '365 days')    x + interval
 *   @AGO('365 days')        now - interval
 *   @IN_SECS($n)            now + $n seconds
 *   @SECS_UNTIL(x)          whole seconds from now until x (rounded up)
 *   @ILIKE(p)               case-insensitive LIKE p with backslash escapes
 *   @FOR_UPDATE             row lock (PostgreSQL); SQLite locks the database instead
 *   @FOR_UPDATE_OF(t)       same, for one table of a join
 *   @INT(x) @BOOL(x)        casts of text parameters
 *   @DATE(x) @DATE_TEXT(x)  date parameter / date column as YYYY-MM-DD
 *
 * Parameters are text ($1, $2, …); booleans are passed as "1" / "0".
 */

typedef enum { DB_POSTGRES, DB_SQLITE } db_engine_t;

typedef struct db_conn db_conn_t;
typedef struct db_result db_result_t;

/* Active engine, set by db_pool_init(). */
extern db_engine_t g_db_engine;

bool db_pool_init(const char *database_url, int size);
void db_pool_close(void);

/* Borrow a connection; blocks until one is free. Never returns NULL. */
db_conn_t *db_acquire(void);
void db_release(db_conn_t *conn);

/* Run a query; NULL on error (logged, except unique violations). Free with db_result_free(). */
db_result_t *db_query(db_conn_t *conn, const char *sql, int nparams, const char *const *params);
bool db_exec(db_conn_t *conn, const char *sql, int nparams, const char *const *params);
void db_result_free(db_result_t *r);

int db_rows(const db_result_t *r);
long long db_affected(const db_result_t *r);  /* rows changed by INSERT/UPDATE/DELETE */
const char *db_str(const db_result_t *r, int row, const char *col);  /* NULL for SQL NULL */
long long db_int(const db_result_t *r, int row, const char *col);
bool db_bool(const db_result_t *r, int row, const char *col);

/* Write transactions: SQLite takes the write lock up front (BEGIN IMMEDIATE). */
bool db_begin(db_conn_t *conn);
bool db_commit(db_conn_t *conn);
void db_rollback(db_conn_t *conn);
bool db_in_transaction(db_conn_t *conn);

/* "23505" after a unique violation on either engine, otherwise "" or the SQLSTATE. */
const char *db_last_sqlstate(db_conn_t *conn);

/* Apply spec/db/migrations/<engine> (embedded at build time); idempotent. */
bool db_migrate(db_conn_t *conn);

/* Expand the markers above for the active engine. Caller frees. */
char *db_sql(const char *sql);

/* Per-request timings for Server-Timing (reset by the request handler). */
typedef struct {
    double db_ms;      /* executing queries */
    int db_queries;
    double pool_ms;    /* waiting for a free connection */
    double hash_ms;    /* password hashing / verification */
} db_timing_t;
extern _Thread_local db_timing_t g_timing;

#endif
