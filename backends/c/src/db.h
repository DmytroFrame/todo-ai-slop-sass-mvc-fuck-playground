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

/* read_url (DATABASE_READ_URL, may be NULL): a PostgreSQL replica pool for reads. */
bool db_pool_init(const char *database_url, const char *read_url, int size);
void db_pool_close(void);
bool db_has_replica(void);

/*
 * A handle for one request (or command). It borrows a pooled connection on the first
 * query, blocking until one is free, and keeps it until db_park() or db_release().
 * With db_prefer_replica(), SELECTs outside a transaction use the replica pool; the
 * first other statement moves the handle to the primary for the rest of its life.
 */
db_conn_t *db_acquire(void);
void db_release(db_conn_t *conn);
/* Give the connection back unless a transaction is open (e.g. before hashing a password). */
void db_park(db_conn_t *conn);
void db_prefer_replica(db_conn_t *conn, bool on);
bool db_on_replica(const db_conn_t *conn);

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
