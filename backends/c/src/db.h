#ifndef TASKLY_DB_H
#define TASKLY_DB_H

#include <libpq-fe.h>
#include <stdbool.h>

bool db_pool_init(const char *conninfo, int size);
void db_pool_close(void);

/* Borrow a connection; blocks until one is free. Never returns NULL. */
PGconn *db_acquire(void);
void db_release(PGconn *conn);

/*
 * Run a parameterized query (text params, NULL means SQL NULL).
 * Returns the result on success (caller PQclear()s), NULL on error (logged).
 */
PGresult *db_query(PGconn *conn, const char *sql, int nparams, const char *const *params);
/* Run a statement and discard the result; returns success. */
bool db_exec(PGconn *conn, const char *sql, int nparams, const char *const *params);

bool db_begin(PGconn *conn);
bool db_commit(PGconn *conn);
void db_rollback(PGconn *conn);

/* SQLSTATE of the last failed query on this connection, e.g. "23505", or "". */
const char *db_last_sqlstate(PGconn *conn);

/* Apply embedded schema migrations; idempotent. */
bool db_migrate(PGconn *conn);

/* Convenience accessors for result cells. */
const char *db_str(const PGresult *r, int row, const char *col);  /* NULL for SQL NULL */
long long db_int(const PGresult *r, int row, const char *col);
bool db_bool(const PGresult *r, int row, const char *col);

#endif
