#include "config.h"

#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#include "util.h"

config_t g_config;

static const char *env_str(const char *name, const char *def) {
    const char *v = getenv(name);
    return (v && *v) ? v : def;
}

static char *env_dup(const char *name, const char *def) {
    const char *v = env_str(name, def);
    return v ? xstrdup(v) : NULL;
}

static bool env_bool(const char *name, bool def) {
    const char *v = env_str(name, NULL);
    if (!v) return def;
    return str_eq_nocase(v, "1") || str_eq_nocase(v, "true") || str_eq_nocase(v, "yes") ||
           str_eq_nocase(v, "on");
}

static bool env_int(const char *name, int def, int min, int max, int *out) {
    const char *v = env_str(name, NULL);
    if (!v) {
        *out = def;
        return true;
    }
    int64_t n;
    if (!parse_int64(v, &n) || n < min || n > max) {
        log_error("config: %s must be an integer in [%d, %d]", name, min, max);
        return false;
    }
    *out = (int)n;
    return true;
}

bool config_load(void) {
    config_t *c = &g_config;
    bool ok = true;

    c->debug = env_bool("DEBUG", false);
    c->host = env_dup("HOST", "0.0.0.0");
    ok &= env_int("PORT", 8080, 1, 65535, &c->port);
    ok &= env_int("WORKERS", 16, 1, 4096, &c->workers);
    ok &= env_int("DB_POOL_SIZE", c->workers, 1, 1024, &c->db_pool_size);
    ok &= env_int("MAX_BODY_BYTES", 1024 * 1024, 1024, 64 * 1024 * 1024, &c->max_body_bytes);
    ok &= env_int("IDLE_TIMEOUT", 10, 1, 3600, &c->idle_timeout_sec);
    ok &= env_int("MAX_CONNECTIONS", 65536, 1, 1 << 20, &c->max_connections);
    c->trust_proxy = env_bool("TRUST_PROXY", false);
    c->cors_allow_origin = env_dup("CORS_ALLOW_ORIGIN", NULL);

    c->database_url = env_dup("DATABASE_URL", "postgresql://taskly:taskly@localhost:5432/taskly_c");
    c->database_read_url = env_dup("DATABASE_READ_URL", "");
    ok &= env_int("READ_AFTER_WRITE_SECONDS", 2, 0, 3600, &c->read_after_write_secs);

    c->jwt_secret = env_dup("JWT_SECRET", NULL);
    if (!c->jwt_secret) {
        if (!c->debug) {
            log_error("config: JWT_SECRET must be set when DEBUG is off");
            ok = false;
        } else {
            c->jwt_secret = xstrdup("dev-insecure-jwt-secret-change-me-please-0123456789");
        }
    } else if (strlen(c->jwt_secret) < 32) {
        log_error("config: JWT_SECRET must be at least 32 characters");
        ok = false;
    }
    ok &= env_int("ACCESS_TOKEN_TTL", 15 * 60, 30, 24 * 3600, &c->access_token_ttl);
    int memory, iterations, parallelism;
    ok &= env_int("ARGON2_MEMORY_KIB", 19456, 8, 4194304, &memory);
    ok &= env_int("ARGON2_ITERATIONS", 2, 1, 100, &iterations);
    ok &= env_int("ARGON2_PARALLELISM", 1, 1, 64, &parallelism);
    c->argon2 = (argon2_params_t){(uint32_t)memory, (uint32_t)iterations, (uint32_t)parallelism};
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    ok &= env_int("HASH_CONCURRENCY", cpus > 0 ? (int)cpus : 1, 1, 1024, &c->hash_concurrency);

    c->app_url = env_dup("APP_URL", "http://localhost:3000");
    size_t n = strlen(c->app_url);
    if (n && c->app_url[n - 1] == '/') c->app_url[n - 1] = '\0';
    c->site_name = env_dup("SITE_NAME", "Taskly");

    c->email_backend = env_dup("EMAIL_BACKEND", "console");
    c->smtp_url = env_dup("SMTP_URL", NULL);
    c->smtp_user = env_dup("SMTP_USER", NULL);
    c->smtp_password = env_dup("SMTP_PASSWORD", NULL);
    c->smtp_tls = env_bool("SMTP_TLS", true);
    c->email_from = env_dup("EMAIL_FROM", "noreply@localhost");
    if (strcmp(c->email_backend, "smtp") == 0 && !c->smtp_url) {
        log_error("config: SMTP_URL is required when EMAIL_BACKEND=smtp");
        ok = false;
    } else if (strcmp(c->email_backend, "smtp") != 0 && strcmp(c->email_backend, "console") != 0) {
        log_error("config: EMAIL_BACKEND must be 'console' or 'smtp'");
        ok = false;
    }

    ok &= env_int("AUTH_RATE_LIMIT", 30, 0, 100000, &c->auth_rate_limit);
    /* Browsers only send Secure cookies over HTTPS; allow plain HTTP in local development. */
    c->cookie_secure = env_bool("COOKIE_SECURE", !c->debug);
    c->server_timing = env_bool("SERVER_TIMING", false);
    return ok;
}
