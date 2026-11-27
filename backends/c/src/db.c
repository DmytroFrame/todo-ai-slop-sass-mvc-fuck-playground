#include "db.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crypto.h"
#include "migrations.h"
#include "util.h"

static struct {
    PGconn **conns;
    bool *busy;
    int size;
    pthread_mutex_t mutex;
    pthread_cond_t available;
} pool = {.mutex = PTHREAD_MUTEX_INITIALIZER, .available = PTHREAD_COND_INITIALIZER};

/* Per-thread SQLSTATE of the last error (connections are used by one thread at a time). */
static _Thread_local char last_sqlstate[6];

static PGconn *connect_one(const char *conninfo) {
    PGconn *conn = PQconnectdb(conninfo);
    if (PQstatus(conn) != CONNECTION_OK) {
        log_error("database connection failed: %s", PQerrorMessage(conn));
        PQfinish(conn);
        return NULL;
    }
    /* All timestamps are exchanged in UTC; CURRENT_DATE is the UTC date.
       Server NOTICEs (e.g. "already exists, skipping") would only clutter the log. */
    PGresult *r = PQexec(conn, "SET TIME ZONE 'UTC'; SET client_min_messages = warning");
    PQclear(r);
    return conn;
}

bool db_pool_init(const char *conninfo, int size) {
    pool.conns = xcalloc((size_t)size, sizeof *pool.conns);
    pool.busy = xcalloc((size_t)size, sizeof *pool.busy);
    pool.size = size;
    for (int i = 0; i < size; i++) {
        pool.conns[i] = connect_one(conninfo);
        if (!pool.conns[i]) return false;
    }
    return true;
}

void db_pool_close(void) {
    for (int i = 0; i < pool.size; i++) {
        if (pool.conns[i]) PQfinish(pool.conns[i]);
    }
    free(pool.conns);
    free(pool.busy);
    pool.conns = NULL;
    pool.busy = NULL;
    pool.size = 0;
}

PGconn *db_acquire(void) {
    pthread_mutex_lock(&pool.mutex);
    for (;;) {
        for (int i = 0; i < pool.size; i++) {
            if (!pool.busy[i]) {
                pool.busy[i] = true;
                PGconn *conn = pool.conns[i];
                pthread_mutex_unlock(&pool.mutex);
                if (PQstatus(conn) != CONNECTION_OK) {
                    log_info("database connection lost, reconnecting");
                    PQreset(conn);
                    PQclear(PQexec(conn, "SET TIME ZONE 'UTC'"));
                }
                return conn;
            }
        }
        pthread_cond_wait(&pool.available, &pool.mutex);
    }
}

void db_release(PGconn *conn) {
    /* Never hand out a connection stuck inside a transaction. */
    if (PQtransactionStatus(conn) != PQTRANS_IDLE) PQclear(PQexec(conn, "ROLLBACK"));
    pthread_mutex_lock(&pool.mutex);
    for (int i = 0; i < pool.size; i++) {
        if (pool.conns[i] == conn) {
            pool.busy[i] = false;
            break;
        }
    }
    pthread_cond_signal(&pool.available);
    pthread_mutex_unlock(&pool.mutex);
}

PGresult *db_query(PGconn *conn, const char *sql, int nparams, const char *const *params) {
    last_sqlstate[0] = '\0';
    PGresult *r = PQexecParams(conn, sql, nparams, NULL, params, NULL, NULL, 0);
    ExecStatusType st = PQresultStatus(r);
    if (st == PGRES_TUPLES_OK || st == PGRES_COMMAND_OK) return r;

    const char *state = PQresultErrorField(r, PG_DIAG_SQLSTATE);
    snprintf(last_sqlstate, sizeof last_sqlstate, "%s", state ? state : "");
    /* Unique violations are expected (e.g. duplicate email) and handled by callers. */
    if (strcmp(last_sqlstate, "23505") != 0) {
        log_error("query failed [%s]: %s", last_sqlstate, PQresultErrorMessage(r));
    }
    PQclear(r);
    return NULL;
}

bool db_exec(PGconn *conn, const char *sql, int nparams, const char *const *params) {
    PGresult *r = db_query(conn, sql, nparams, params);
    if (!r) return false;
    PQclear(r);
    return true;
}

bool db_begin(PGconn *conn) { return db_exec(conn, "BEGIN", 0, NULL); }
bool db_commit(PGconn *conn) { return db_exec(conn, "COMMIT", 0, NULL); }
void db_rollback(PGconn *conn) { db_exec(conn, "ROLLBACK", 0, NULL); }

const char *db_last_sqlstate(PGconn *conn) {
    (void)conn;
    return last_sqlstate;
}

const char *db_str(const PGresult *r, int row, const char *col) {
    int c = PQfnumber(r, col);
    if (c < 0 || PQgetisnull(r, row, c)) return NULL;
    return PQgetvalue(r, row, c);
}

long long db_int(const PGresult *r, int row, const char *col) {
    const char *v = db_str(r, row, col);
    return v ? strtoll(v, NULL, 10) : 0;
}

bool db_bool(const PGresult *r, int row, const char *col) {
    const char *v = db_str(r, row, col);
    return v && v[0] == 't';
}

/*
 * Migration runner for spec/db/migrations/postgres (embedded at build time,
 * see cmake/embed_migrations.cmake). Protocol: spec/db/schema.md, "Migrations".
 */
bool db_migrate(PGconn *conn) {
    /* Serialize concurrent runners (several replicas or backends starting at once). */
    if (!db_begin(conn) || !db_exec(conn, "SELECT pg_advisory_xact_lock(727274)", 0, NULL) ||
        !db_exec(conn,
                 "CREATE TABLE IF NOT EXISTS schema_migrations ("
                 "  version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,"
                 "  applied_at TIMESTAMPTZ NOT NULL DEFAULT now())",
                 0, NULL)) {
        db_rollback(conn);
        return false;
    }

    for (int i = 0; i < MIGRATION_COUNT; i++) {
        const migration_t *m = &MIGRATIONS[i];
        char *sql = xstrndup((const char *)m->sql, m->len);
        char checksum[65], version[16];
        crypto_sha256_hex(sql, checksum);
        snprintf(version, sizeof version, "%d", m->version);

        const char *lookup[] = {version};
        PGresult *r = db_query(conn, "SELECT checksum FROM schema_migrations WHERE version = $1", 1, lookup);
        if (!r) goto fail_sql;
        if (PQntuples(r) == 1) {
            /* Already applied: the file must not have changed since. */
            bool same = strcmp(db_str(r, 0, "checksum"), checksum) == 0;
            PQclear(r);
            if (!same) {
                log_error("migration %04d_%s was edited after being applied (checksum mismatch)", m->version, m->name);
                goto fail_sql;
            }
            free(sql);
            continue;
        }
        PQclear(r);

        /* PQexec (not PQexecParams) so a migration may contain several statements. */
        PGresult *mr = PQexec(conn, sql);
        bool applied = PQresultStatus(mr) == PGRES_COMMAND_OK;
        if (!applied) log_error("migration %04d_%s failed: %s", m->version, m->name, PQresultErrorMessage(mr));
        PQclear(mr);
        const char *record[] = {version, m->name, checksum};
        if (!applied ||
            !db_exec(conn, "INSERT INTO schema_migrations (version, name, checksum) VALUES ($1, $2, $3)", 3, record)) {
            goto fail_sql;
        }
        free(sql);
        log_info("applied migration %04d_%s", m->version, m->name);
        continue;

    fail_sql:
        free(sql);
        db_rollback(conn); /* all pending migrations apply together or not at all */
        return false;
    }
    return db_commit(conn);
}
