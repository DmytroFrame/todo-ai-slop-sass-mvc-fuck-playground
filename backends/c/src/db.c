/*
 * Connection pool and query execution for PostgreSQL (libpq) and SQLite.
 */
#include "db.h"

#include <libpq-fe.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crypto.h"
#include "migrations.h"
#include "util.h"

db_engine_t g_db_engine = DB_POSTGRES;
_Thread_local db_timing_t g_timing;

struct db_conn {
    PGconn *pg;
    sqlite3 *lite;
    char sqlstate[6];  /* of the last failed query */
};

struct db_result {
    PGresult *pg;      /* PostgreSQL: the libpq result */
    /* SQLite: rows copied out of the statement */
    int nrows, ncols;
    char **names;      /* ncols */
    char **cells;      /* nrows * ncols, NULL for SQL NULL */
    long long affected;
};

static struct {
    db_conn_t *conns;
    bool *busy;
    int size;
    char *url;
    pthread_mutex_t mutex;
    pthread_cond_t available;
} pool = {.mutex = PTHREAD_MUTEX_INITIALIZER, .available = PTHREAD_COND_INITIALIZER};

/* ------------------------------------------------------------- connecting */

static bool connect_pg(db_conn_t *c, const char *url) {
    c->pg = PQconnectdb(url);
    if (PQstatus(c->pg) != CONNECTION_OK) {
        log_error("database connection failed: %s", PQerrorMessage(c->pg));
        return false;
    }
    /* UTC everywhere (CURRENT_DATE is the UTC date); server NOTICEs would only clutter the log. */
    PQclear(PQexec(c->pg, "SET TIME ZONE 'UTC'; SET client_min_messages = warning"));
    return true;
}

static bool connect_sqlite(db_conn_t *c, const char *path) {
    /* Each connection is used by one thread at a time, so no SQLite-level mutex. */
    int rc = sqlite3_open_v2(path, &c->lite, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, NULL);
    if (rc != SQLITE_OK) {
        log_error("cannot open SQLite database %s: %s", path, c->lite ? sqlite3_errmsg(c->lite) : sqlite3_errstr(rc));
        return false;
    }
    /* WAL: readers never block the writer; busy_timeout: writers queue instead of failing. */
    char *err = NULL;
    if (sqlite3_exec(c->lite,
                     "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL; "
                     "PRAGMA foreign_keys = ON; PRAGMA busy_timeout = 10000;",
                     NULL, NULL, &err) != SQLITE_OK) {
        log_error("SQLite setup failed: %s", err);
        sqlite3_free(err);
        return false;
    }
    return true;
}

static bool connect_one(db_conn_t *c) {
    memset(c, 0, sizeof *c);
    if (g_db_engine == DB_SQLITE) return connect_sqlite(c, pool.url + strlen("sqlite://"));
    return connect_pg(c, pool.url);
}

bool db_pool_init(const char *database_url, int size) {
    if (strncmp(database_url, "sqlite:///", 10) == 0) {
        g_db_engine = DB_SQLITE;
        if (sqlite3_libversion_number() < 3035000) {
            log_error("SQLite >= 3.35 is required (RETURNING); found %s", sqlite3_libversion());
            return false;
        }
    } else if (strncmp(database_url, "postgres", 8) == 0) {
        g_db_engine = DB_POSTGRES;
    } else {
        log_error("DATABASE_URL must start with postgresql:// or sqlite:///");
        return false;
    }
    pool.url = xstrdup(database_url);
    pool.conns = xcalloc((size_t)size, sizeof *pool.conns);
    pool.busy = xcalloc((size_t)size, sizeof *pool.busy);
    pool.size = size;
    for (int i = 0; i < size; i++) {
        if (!connect_one(&pool.conns[i])) return false;
    }
    return true;
}

void db_pool_close(void) {
    for (int i = 0; i < pool.size; i++) {
        if (pool.conns[i].pg) PQfinish(pool.conns[i].pg);
        if (pool.conns[i].lite) sqlite3_close(pool.conns[i].lite);
    }
    free(pool.conns);
    free(pool.busy);
    free(pool.url);
    pool.conns = NULL;
    pool.busy = NULL;
    pool.url = NULL;
    pool.size = 0;
}

db_conn_t *db_acquire(void) {
    double started = now_monotonic_ms();
    pthread_mutex_lock(&pool.mutex);
    for (;;) {
        for (int i = 0; i < pool.size; i++) {
            if (!pool.busy[i]) {
                pool.busy[i] = true;
                db_conn_t *conn = &pool.conns[i];
                pthread_mutex_unlock(&pool.mutex);
                g_timing.pool_ms += now_monotonic_ms() - started;
                if (conn->pg && PQstatus(conn->pg) != CONNECTION_OK) {
                    log_info("database connection lost, reconnecting");
                    PQreset(conn->pg);
                    PQclear(PQexec(conn->pg, "SET TIME ZONE 'UTC'; SET client_min_messages = warning"));
                }
                return conn;
            }
        }
        pthread_cond_wait(&pool.available, &pool.mutex);
    }
}

void db_release(db_conn_t *conn) {
    /* Never hand out a connection stuck inside a transaction. */
    if (db_in_transaction(conn)) db_rollback(conn);
    pthread_mutex_lock(&pool.mutex);
    pool.busy[conn - pool.conns] = false;
    pthread_cond_signal(&pool.available);
    pthread_mutex_unlock(&pool.mutex);
}

/* ---------------------------------------------------------------- queries */

static db_result_t *query_pg(db_conn_t *c, const char *sql, int nparams, const char *const *params) {
    PGresult *r = PQexecParams(c->pg, sql, nparams, NULL, params, NULL, NULL, 0);
    ExecStatusType st = PQresultStatus(r);
    if (st == PGRES_TUPLES_OK || st == PGRES_COMMAND_OK) {
        db_result_t *res = xcalloc(1, sizeof *res);
        res->pg = r;
        res->affected = strtoll(PQcmdTuples(r), NULL, 10);
        return res;
    }
    const char *state = PQresultErrorField(r, PG_DIAG_SQLSTATE);
    snprintf(c->sqlstate, sizeof c->sqlstate, "%s", state ? state : "");
    /* Unique violations are expected (e.g. duplicate email) and handled by callers. */
    if (strcmp(c->sqlstate, "23505") != 0) log_error("query failed [%s]: %s", c->sqlstate, PQresultErrorMessage(r));
    PQclear(r);
    return NULL;
}

/* "42" binds as an integer, so INTEGER columns and LIMIT get numbers; "007" or "4.2" stay text. */
static bool canonical_int(const char *s) {
    const char *p = s + (*s == '-');
    size_t n = strlen(p);
    if (n == 0 || n > 18 || (p[0] == '0' && n > 1)) return false;
    for (; *p; p++) {
        if (*p < '0' || *p > '9') return false;
    }
    return true;
}

static db_result_t *query_sqlite(db_conn_t *c, const char *sql, int nparams, const char *const *params) {
    sqlite3_stmt *stmt = NULL;
    db_result_t *res = NULL;
    if (sqlite3_prepare_v2(c->lite, sql, -1, &stmt, NULL) != SQLITE_OK) goto fail;
    for (int i = 0; i < nparams; i++) {
        char name[16];
        snprintf(name, sizeof name, "$%d", i + 1);
        int idx = sqlite3_bind_parameter_index(stmt, name);
        if (idx == 0) continue; /* parameter not used by this statement */
        int rc = !params[i]               ? sqlite3_bind_null(stmt, idx)
                 : canonical_int(params[i]) ? sqlite3_bind_int64(stmt, idx, strtoll(params[i], NULL, 10))
                                            : sqlite3_bind_text(stmt, idx, params[i], -1, SQLITE_TRANSIENT);
        if (rc != SQLITE_OK) goto fail;
    }

    res = xcalloc(1, sizeof *res);
    res->ncols = sqlite3_column_count(stmt);
    res->names = xcalloc((size_t)res->ncols + 1, sizeof *res->names);
    for (int k = 0; k < res->ncols; k++) res->names[k] = xstrdup(sqlite3_column_name(stmt, k));
    size_t cap = 0;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if ((size_t)(res->nrows + 1) * (size_t)res->ncols > cap) {
            cap = cap ? cap * 2 : (size_t)res->ncols * 8 + 8;
            res->cells = xrealloc(res->cells, cap * sizeof *res->cells);
        }
        for (int k = 0; k < res->ncols; k++) {
            const unsigned char *v = sqlite3_column_text(stmt, k);
            res->cells[res->nrows * res->ncols + k] = v ? xstrdup((const char *)v) : NULL;
        }
        res->nrows++;
    }
    if (rc != SQLITE_DONE) goto fail;
    res->affected = sqlite3_changes(c->lite);
    sqlite3_finalize(stmt);
    return res;

fail: {
        int code = sqlite3_extended_errcode(c->lite);
        bool unique = code == SQLITE_CONSTRAINT_UNIQUE || code == SQLITE_CONSTRAINT_PRIMARYKEY;
        snprintf(c->sqlstate, sizeof c->sqlstate, "%s", unique ? "23505" : "S0000");
        if (!unique) log_error("query failed [sqlite %d]: %s", code, sqlite3_errmsg(c->lite));
        sqlite3_finalize(stmt);
        db_result_free(res);
        return NULL;
    }
}

db_result_t *db_query(db_conn_t *conn, const char *sql, int nparams, const char *const *params) {
    conn->sqlstate[0] = '\0';
    char *expanded = db_sql(sql);
    double started = now_monotonic_ms();
    db_result_t *r = g_db_engine == DB_POSTGRES ? query_pg(conn, expanded, nparams, params)
                                                : query_sqlite(conn, expanded, nparams, params);
    g_timing.db_ms += now_monotonic_ms() - started;
    g_timing.db_queries++;
    free(expanded);
    return r;
}

bool db_exec(db_conn_t *conn, const char *sql, int nparams, const char *const *params) {
    db_result_t *r = db_query(conn, sql, nparams, params);
    db_result_free(r);
    return r != NULL;
}

void db_result_free(db_result_t *r) {
    if (!r) return;
    if (r->pg) PQclear(r->pg);
    for (int i = 0; r->names && i < r->ncols; i++) free(r->names[i]);
    for (int i = 0; r->cells && i < r->nrows * r->ncols; i++) free(r->cells[i]);
    free(r->names);
    free(r->cells);
    free(r);
}

int db_rows(const db_result_t *r) {
    return r->pg ? PQntuples(r->pg) : r->nrows;
}

long long db_affected(const db_result_t *r) {
    return r->affected;
}

const char *db_str(const db_result_t *r, int row, const char *col) {
    if (r->pg) {
        int c = PQfnumber(r->pg, col);
        if (c < 0 || row >= PQntuples(r->pg) || PQgetisnull(r->pg, row, c)) return NULL;
        return PQgetvalue(r->pg, row, c);
    }
    if (row >= r->nrows) return NULL;
    for (int k = 0; k < r->ncols; k++) {
        if (strcmp(r->names[k], col) == 0) return r->cells[row * r->ncols + k];
    }
    return NULL;
}

long long db_int(const db_result_t *r, int row, const char *col) {
    const char *v = db_str(r, row, col);
    return v ? strtoll(v, NULL, 10) : 0;
}

bool db_bool(const db_result_t *r, int row, const char *col) {
    const char *v = db_str(r, row, col);
    return v && (v[0] == 't' || v[0] == '1'); /* PostgreSQL 't', SQLite 1 */
}

/* ----------------------------------------------------------- transactions */

bool db_begin(db_conn_t *conn) {
    return db_exec(conn, g_db_engine == DB_SQLITE ? "BEGIN IMMEDIATE" : "BEGIN", 0, NULL);
}

bool db_commit(db_conn_t *conn) { return db_exec(conn, "COMMIT", 0, NULL); }
void db_rollback(db_conn_t *conn) { db_exec(conn, "ROLLBACK", 0, NULL); }

bool db_in_transaction(db_conn_t *conn) {
    if (conn->pg) return PQtransactionStatus(conn->pg) != PQTRANS_IDLE;
    return !sqlite3_get_autocommit(conn->lite);
}

const char *db_last_sqlstate(db_conn_t *conn) {
    return conn->sqlstate;
}

/* ------------------------------------------------------------- migrations */

/* Run a multi-statement migration file inside the current transaction. */
static bool exec_script(db_conn_t *conn, const char *sql) {
    if (conn->pg) {
        PGresult *r = PQexec(conn->pg, sql); /* PQexec (not PQexecParams): several statements */
        bool ok = PQresultStatus(r) == PGRES_COMMAND_OK;
        if (!ok) log_error("%s", PQresultErrorMessage(r));
        PQclear(r);
        return ok;
    }
    char *err = NULL;
    bool ok = sqlite3_exec(conn->lite, sql, NULL, NULL, &err) == SQLITE_OK; /* no implicit COMMIT */
    if (!ok) log_error("%s", err);
    sqlite3_free(err);
    return ok;
}

/*
 * Migration runner for spec/db/migrations/<engine> (embedded at build time,
 * see cmake/embed_migrations.cmake). Protocol: spec/db/schema.md, "Migrations".
 */
bool db_migrate(db_conn_t *conn) {
    bool pg = g_db_engine == DB_POSTGRES;
    const migration_t *migrations = pg ? MIGRATIONS_POSTGRES : MIGRATIONS_SQLITE;
    int count = pg ? MIGRATION_COUNT_POSTGRES : MIGRATION_COUNT_SQLITE;

    /* Serialize concurrent runners: advisory lock, or SQLite's write lock (BEGIN IMMEDIATE). */
    if (!db_begin(conn) || (pg && !db_exec(conn, "SELECT pg_advisory_xact_lock(727274)", 0, NULL)) ||
        !db_exec(conn,
                 pg ? "CREATE TABLE IF NOT EXISTS schema_migrations ("
                      "  version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,"
                      "  applied_at TIMESTAMPTZ NOT NULL DEFAULT now())"
                    : "CREATE TABLE IF NOT EXISTS schema_migrations ("
                      "  version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,"
                      "  applied_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%d %H:%M:%f', 'now')))",
                 0, NULL)) {
        db_rollback(conn);
        return false;
    }

    for (int i = 0; i < count; i++) {
        const migration_t *m = &migrations[i];
        char *sql = xstrndup((const char *)m->sql, m->len);
        char checksum[65], version[16];
        crypto_sha256_hex(sql, checksum);
        snprintf(version, sizeof version, "%d", m->version);

        const char *lookup[] = {version};
        db_result_t *r = db_query(conn, "SELECT checksum FROM schema_migrations WHERE version = $1", 1, lookup);
        if (!r) goto fail;
        if (db_rows(r) == 1) {
            /* Already applied: the file must not have changed since. */
            bool same = strcmp(db_str(r, 0, "checksum"), checksum) == 0;
            db_result_free(r);
            if (!same) {
                log_error("migration %04d_%s was edited after being applied (checksum mismatch)", m->version, m->name);
                goto fail;
            }
            free(sql);
            continue;
        }
        db_result_free(r);

        const char *record[] = {version, m->name, checksum};
        if (!exec_script(conn, sql) ||
            !db_exec(conn, "INSERT INTO schema_migrations (version, name, checksum) VALUES ($1, $2, $3)", 3, record)) {
            log_error("migration %04d_%s failed", m->version, m->name);
            goto fail;
        }
        free(sql);
        log_info("applied migration %04d_%s", m->version, m->name);
        continue;

    fail:
        free(sql);
        db_rollback(conn); /* all pending migrations apply together or not at all */
        return false;
    }
    return db_commit(conn);
}
