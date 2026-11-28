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
#include <strings.h>

#include "crypto.h"
#include "migrations.h"
#include "util.h"

db_engine_t g_db_engine = DB_POSTGRES;
_Thread_local db_timing_t g_timing;

/* A physical connection, owned by a pool. */
typedef struct {
    PGconn *pg;
    sqlite3 *lite;
} phys_t;

/*
 * What callers hold for one request: it borrows a physical connection on the first
 * query and gives it back on db_park()/db_release(), so a request does not keep a
 * connection while it hashes a password. Reads may go to the replica pool (db.h).
 */
struct db_conn {
    phys_t *phys;      /* NULL while parked */
    int from;          /* pool index of phys */
    bool read_only;    /* reads may use the replica pool */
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

typedef struct {
    phys_t *conns;
    bool *busy;
    int size;
    pthread_mutex_t mutex;
    pthread_cond_t available;
} pool_t;

enum { PRIMARY, REPLICA };
static pool_t pools[2] = {
    {.mutex = PTHREAD_MUTEX_INITIALIZER, .available = PTHREAD_COND_INITIALIZER},
    {.mutex = PTHREAD_MUTEX_INITIALIZER, .available = PTHREAD_COND_INITIALIZER},
};

/* ------------------------------------------------------------- connecting */

static void pg_session_setup(PGconn *pg) {
    /* UTC everywhere (CURRENT_DATE is the UTC date); server NOTICEs would only clutter the log.
     * Behind PgBouncer in transaction mode a SET may land on another server connection,
     * so servers must default to UTC as well (spec/db/schema.md). */
    PQclear(PQexec(pg, "SET TIME ZONE 'UTC'; SET client_min_messages = warning"));
}

static bool connect_pg(phys_t *c, const char *url) {
    c->pg = PQconnectdb(url);
    if (PQstatus(c->pg) != CONNECTION_OK) {
        log_error("database connection failed: %s", PQerrorMessage(c->pg));
        return false;
    }
    pg_session_setup(c->pg);
    return true;
}

static bool connect_sqlite(phys_t *c, const char *path) {
    /* Each connection is used by one thread at a time, so no SQLite-level mutex. */
    int rc = sqlite3_open_v2(path, &c->lite, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, NULL);
    if (rc != SQLITE_OK) {
        log_error("cannot open SQLite database %s: %s", path, c->lite ? sqlite3_errmsg(c->lite) : sqlite3_errstr(rc));
        return false;
    }
    /* WAL: readers never block the writer; busy_timeout: writers queue instead of failing.
     * journal_size_limit: truncate the WAL after a checkpoint instead of keeping its peak size. */
    char *err = NULL;
    if (sqlite3_exec(c->lite,
                     "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL; "
                     "PRAGMA foreign_keys = ON; PRAGMA busy_timeout = 10000; "
                     "PRAGMA journal_size_limit = 67108864;",
                     NULL, NULL, &err) != SQLITE_OK) {
        log_error("SQLite setup failed: %s", err);
        sqlite3_free(err);
        return false;
    }
    return true;
}

static bool pool_open(pool_t *pool, const char *url, int size) {
    pool->conns = xcalloc((size_t)size, sizeof *pool->conns);
    pool->busy = xcalloc((size_t)size, sizeof *pool->busy);
    pool->size = size;
    for (int i = 0; i < size; i++) {
        bool ok = g_db_engine == DB_SQLITE ? connect_sqlite(&pool->conns[i], url + strlen("sqlite://"))
                                           : connect_pg(&pool->conns[i], url);
        if (!ok) return false;
    }
    return true;
}

bool db_pool_init(const char *database_url, const char *read_url, int size) {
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
    if (read_url && *read_url) {
        if (g_db_engine != DB_POSTGRES || strncmp(read_url, "postgres", 8) != 0) {
            log_error("DATABASE_READ_URL needs PostgreSQL for both URLs");
            return false;
        }
        if (!pool_open(&pools[REPLICA], read_url, size)) return false;
    }
    return pool_open(&pools[PRIMARY], database_url, size);
}

void db_pool_close(void) {
    for (int p = 0; p < 2; p++) {
        pool_t *pool = &pools[p];
        for (int i = 0; i < pool->size; i++) {
            if (pool->conns[i].pg) PQfinish(pool->conns[i].pg);
            if (pool->conns[i].lite) sqlite3_close(pool->conns[i].lite);
        }
        free(pool->conns);
        free(pool->busy);
        pool->conns = NULL;
        pool->busy = NULL;
        pool->size = 0;
    }
}

bool db_has_replica(void) {
    return pools[REPLICA].size > 0;
}

static phys_t *borrow(int from) {
    pool_t *pool = &pools[from];
    double started = now_monotonic_ms();
    pthread_mutex_lock(&pool->mutex);
    for (;;) {
        for (int i = 0; i < pool->size; i++) {
            if (!pool->busy[i]) {
                pool->busy[i] = true;
                phys_t *conn = &pool->conns[i];
                pthread_mutex_unlock(&pool->mutex);
                g_timing.pool_ms += now_monotonic_ms() - started;
                if (conn->pg && PQstatus(conn->pg) != CONNECTION_OK) {
                    log_info("database connection lost, reconnecting");
                    PQreset(conn->pg);
                    pg_session_setup(conn->pg);
                }
                return conn;
            }
        }
        pthread_cond_wait(&pool->available, &pool->mutex);
    }
}

static bool phys_in_transaction(const phys_t *c) {
    if (c->pg) return PQtransactionStatus(c->pg) != PQTRANS_IDLE;
    return !sqlite3_get_autocommit(c->lite);
}

static void give_back(db_conn_t *h) {
    pool_t *pool = &pools[h->from];
    pthread_mutex_lock(&pool->mutex);
    pool->busy[h->phys - pool->conns] = false;
    pthread_cond_signal(&pool->available);
    pthread_mutex_unlock(&pool->mutex);
    h->phys = NULL;
}

db_conn_t *db_acquire(void) {
    return xcalloc(1, sizeof(db_conn_t));
}

void db_park(db_conn_t *h) {
    if (h->phys && !phys_in_transaction(h->phys)) give_back(h);
}

void db_release(db_conn_t *h) {
    /* Never hand out a connection stuck inside a transaction. */
    if (h->phys && phys_in_transaction(h->phys)) db_rollback(h);
    db_park(h);
    free(h);
}

void db_prefer_replica(db_conn_t *h, bool on) {
    h->read_only = on && db_has_replica();
    if (h->phys && h->from != (h->read_only ? REPLICA : PRIMARY)) db_park(h);
}

bool db_on_replica(const db_conn_t *h) {
    return h->read_only;
}

static bool is_read(const char *sql) {
    while (*sql == ' ' || *sql == '\n') sql++;
    return strncasecmp(sql, "SELECT", 6) == 0;
}

/* The physical connection for this statement. Any statement other than a SELECT
 * moves the handle to the primary for good, so it reads its own writes afterwards. */
static phys_t *attach(db_conn_t *h, const char *sql) {
    if (h->read_only && !is_read(sql)) h->read_only = false;
    int want = h->read_only ? REPLICA : PRIMARY;
    if (h->phys && h->from != want && !phys_in_transaction(h->phys)) give_back(h);
    if (!h->phys) {
        h->phys = borrow(want);
        h->from = want;
    }
    return h->phys;
}

/* ---------------------------------------------------------------- queries */

static db_result_t *query_pg(db_conn_t *c, phys_t *p, const char *sql, int nparams, const char *const *params) {
    PGresult *r = PQexecParams(p->pg, sql, nparams, NULL, params, NULL, NULL, 0);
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

static db_result_t *query_sqlite(db_conn_t *c, phys_t *p, const char *sql, int nparams, const char *const *params) {
    sqlite3_stmt *stmt = NULL;
    db_result_t *res = NULL;
    if (sqlite3_prepare_v2(p->lite, sql, -1, &stmt, NULL) != SQLITE_OK) goto fail;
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
    res->affected = sqlite3_changes(p->lite);
    sqlite3_finalize(stmt);
    return res;

fail: {
        int code = sqlite3_extended_errcode(p->lite);
        bool unique = code == SQLITE_CONSTRAINT_UNIQUE || code == SQLITE_CONSTRAINT_PRIMARYKEY;
        snprintf(c->sqlstate, sizeof c->sqlstate, "%s", unique ? "23505" : "S0000");
        if (!unique) log_error("query failed [sqlite %d]: %s", code, sqlite3_errmsg(p->lite));
        sqlite3_finalize(stmt);
        db_result_free(res);
        return NULL;
    }
}

db_result_t *db_query(db_conn_t *conn, const char *sql, int nparams, const char *const *params) {
    conn->sqlstate[0] = '\0';
    char *expanded = db_sql(sql);
    phys_t *phys = attach(conn, expanded);
    double started = now_monotonic_ms();
    db_result_t *r = g_db_engine == DB_POSTGRES ? query_pg(conn, phys, expanded, nparams, params)
                                                : query_sqlite(conn, phys, expanded, nparams, params);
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
    return conn->phys && phys_in_transaction(conn->phys);
}

const char *db_last_sqlstate(db_conn_t *conn) {
    return conn->sqlstate;
}

/* ------------------------------------------------------------- migrations */

/* Run a multi-statement migration file inside the current transaction. */
static bool exec_script(db_conn_t *conn, const char *sql) {
    phys_t *p = attach(conn, sql);
    if (p->pg) {
        PGresult *r = PQexec(p->pg, sql); /* PQexec (not PQexecParams): several statements */
        bool ok = PQresultStatus(r) == PGRES_COMMAND_OK;
        if (!ok) log_error("%s", PQresultErrorMessage(r));
        PQclear(r);
        return ok;
    }
    char *err = NULL;
    bool ok = sqlite3_exec(p->lite, sql, NULL, NULL, &err) == SQLITE_OK; /* no implicit COMMIT */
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
