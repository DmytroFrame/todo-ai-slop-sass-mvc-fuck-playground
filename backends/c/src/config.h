#ifndef TASKLY_CONFIG_H
#define TASKLY_CONFIG_H

#include <stdbool.h>

#include "crypto.h"

typedef struct {
    bool debug;
    char *host;
    int port;
    int workers;                /* handler threads (the event loop is one more) */
    int db_pool_size;           /* DB_POOL_SIZE, defaults to WORKERS */
    int max_body_bytes;
    int idle_timeout_sec;
    int max_connections;        /* MAX_CONNECTIONS: open connections; more get 503 */
    bool trust_proxy;           /* use X-Forwarded-For for client IP */
    char *cors_allow_origin;    /* NULL disables CORS headers */

    char *database_url;         /* libpq connection string or URI */
    char *database_read_url;    /* DATABASE_READ_URL: replicas for reads ("" = none) */
    int read_after_write_secs;  /* READ_AFTER_WRITE_SECONDS: a writer's reads stay on the primary */

    char *jwt_secret;
    int access_token_ttl;       /* seconds */
    argon2_params_t argon2;     /* password hashing cost */
    int hash_concurrency;       /* HASH_CONCURRENCY: hashes computed at once (each uses argon2.memory_kib) */

    char *app_url;              /* frontend URL used in email links */
    char *site_name;

    char *email_backend;        /* "console" or "smtp" */
    char *smtp_url;             /* e.g. smtp://smtp.example.com:587 */
    char *smtp_user;
    char *smtp_password;
    bool smtp_tls;
    char *email_from;           /* bare address, e.g. noreply@example.com */

    int auth_rate_limit;        /* requests per minute per IP on auth endpoints */
    bool cookie_secure;         /* Secure flag on the refresh-token cookie */
    bool server_timing;         /* add a Server-Timing header (db, pool, hash, app) */
} config_t;

extern config_t g_config;

/* Load configuration from environment; returns false and logs on error. */
bool config_load(void);

#endif
