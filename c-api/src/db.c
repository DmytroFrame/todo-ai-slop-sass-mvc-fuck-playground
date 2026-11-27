#include "db.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    /* All timestamps are exchanged in UTC; CURRENT_DATE is the UTC date. */
    PGresult *r = PQexec(conn, "SET TIME ZONE 'UTC'");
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
 * Schema migrations, applied in order inside a single transaction.
 * Never edit an applied migration; append a new one instead.
 */
static const char *const MIGRATIONS[] = {
    /* 1: initial schema */
    "CREATE TABLE users ("
    "  id              BIGSERIAL PRIMARY KEY,"
    "  email           TEXT NOT NULL UNIQUE CHECK (email = lower(email)),"
    "  password_hash   TEXT NOT NULL,"
    "  full_name       TEXT NOT NULL DEFAULT '',"
    "  email_verified  BOOLEAN NOT NULL DEFAULT FALSE,"
    "  plan            TEXT NOT NULL DEFAULT 'free',"
    "  is_active       BOOLEAN NOT NULL DEFAULT TRUE,"
    "  token_version   INTEGER NOT NULL DEFAULT 0,"
    "  created_at      TIMESTAMPTZ NOT NULL DEFAULT now(),"
    "  last_login_at   TIMESTAMPTZ"
    ");"
    "CREATE TABLE refresh_tokens ("
    "  id          BIGSERIAL PRIMARY KEY,"
    "  user_id     BIGINT NOT NULL REFERENCES users(id) ON DELETE CASCADE,"
    "  token_hash  CHAR(64) NOT NULL UNIQUE,"
    "  expires_at  TIMESTAMPTZ NOT NULL,"
    "  revoked_at  TIMESTAMPTZ,"
    "  created_at  TIMESTAMPTZ NOT NULL DEFAULT now(),"
    "  user_agent  TEXT NOT NULL DEFAULT '',"
    "  ip          TEXT NOT NULL DEFAULT ''"
    ");"
    "CREATE INDEX refresh_tokens_user_idx ON refresh_tokens(user_id);"
    "CREATE TABLE api_tokens ("
    "  id            BIGSERIAL PRIMARY KEY,"
    "  user_id       BIGINT NOT NULL REFERENCES users(id) ON DELETE CASCADE,"
    "  name          TEXT NOT NULL,"
    "  key_hash      CHAR(64) NOT NULL UNIQUE,"
    "  key_prefix    TEXT NOT NULL,"
    "  created_at    TIMESTAMPTZ NOT NULL DEFAULT now(),"
    "  last_used_at  TIMESTAMPTZ"
    ");"
    "CREATE INDEX api_tokens_user_idx ON api_tokens(user_id);"
    "CREATE TABLE email_tokens ("
    "  id          BIGSERIAL PRIMARY KEY,"
    "  user_id     BIGINT NOT NULL REFERENCES users(id) ON DELETE CASCADE,"
    "  purpose     TEXT NOT NULL CHECK (purpose IN ('verify_email', 'password_reset')),"
    "  token_hash  CHAR(64) NOT NULL UNIQUE,"
    "  expires_at  TIMESTAMPTZ NOT NULL,"
    "  used_at     TIMESTAMPTZ,"
    "  created_at  TIMESTAMPTZ NOT NULL DEFAULT now()"
    ");"
    "CREATE INDEX email_tokens_user_idx ON email_tokens(user_id, purpose);"
    "CREATE TABLE todos ("
    "  id            BIGSERIAL PRIMARY KEY,"
    "  owner_id      BIGINT NOT NULL REFERENCES users(id) ON DELETE CASCADE,"
    "  title         VARCHAR(200) NOT NULL CHECK (length(title) > 0),"
    "  notes         TEXT NOT NULL DEFAULT '',"
    "  priority      SMALLINT NOT NULL DEFAULT 2 CHECK (priority BETWEEN 1 AND 3),"
    "  due_date      DATE,"
    "  is_done       BOOLEAN NOT NULL DEFAULT FALSE,"
    "  completed_at  TIMESTAMPTZ,"
    "  created_at    TIMESTAMPTZ NOT NULL DEFAULT now(),"
    "  updated_at    TIMESTAMPTZ NOT NULL DEFAULT now()"
    ");"
    "CREATE INDEX todos_owner_done_idx ON todos(owner_id, is_done);",
};

bool db_migrate(PGconn *conn) {
    if (!db_exec(conn,
                 "CREATE TABLE IF NOT EXISTS schema_migrations ("
                 "  version INTEGER PRIMARY KEY, applied_at TIMESTAMPTZ NOT NULL DEFAULT now())",
                 0, NULL)) {
        return false;
    }
    /* Serialize concurrent migrators (several replicas starting at once). */
    if (!db_begin(conn) || !db_exec(conn, "SELECT pg_advisory_xact_lock(727274)", 0, NULL)) {
        db_rollback(conn);
        return false;
    }
    PGresult *r = db_query(conn, "SELECT COALESCE(MAX(version), 0) AS v FROM schema_migrations", 0, NULL);
    if (!r) {
        db_rollback(conn);
        return false;
    }
    int current = (int)db_int(r, 0, "v");
    PQclear(r);

    int total = (int)(sizeof MIGRATIONS / sizeof MIGRATIONS[0]);
    for (int v = current + 1; v <= total; v++) {
        /* PQexec (not PQexecParams) so a migration may contain several statements. */
        PGresult *mr = PQexec(conn, MIGRATIONS[v - 1]);
        bool ok = PQresultStatus(mr) == PGRES_COMMAND_OK;
        if (!ok) log_error("migration %d failed: %s", v, PQresultErrorMessage(mr));
        PQclear(mr);
        char vs[16];
        snprintf(vs, sizeof vs, "%d", v);
        const char *params[] = {vs};
        if (!ok || !db_exec(conn, "INSERT INTO schema_migrations(version) VALUES ($1)", 1, params)) {
            db_rollback(conn);
            return false;
        }
        log_info("applied migration %d", v);
    }
    return db_commit(conn);
}
