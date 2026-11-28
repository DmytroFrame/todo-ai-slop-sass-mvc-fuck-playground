#include <curl/curl.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "config.h"
#include "db.h"
#include "mailer.h"
#include "server.h"
#include "util.h"

static int usage(const char *prog) {
    fprintf(stderr,
            "usage: %s <command>\n"
            "  serve               apply migrations and start the HTTP server (default)\n"
            "  migrate             apply database migrations and exit\n"
            "  make-admin <email>  grant admin rights to an existing user\n",
            prog);
    return 2;
}

/* make-admin <email>: exit 1 if there is no such user (spec/README.md §7). */
static int make_admin(const char *email_in) {
    char *email = xstrdup(email_in);
    char *trimmed = str_trim(email);
    str_tolower(trimmed);
    db_conn_t *conn = db_acquire();
    const char *params[] = {trimmed};
    db_result_t *r = db_query(conn, "UPDATE users SET is_admin = TRUE WHERE email = $1 RETURNING id", 1, params);
    int rc = 1;
    if (r && db_rows(r) == 1) {
        printf("%s is now an admin\n", trimmed);
        rc = 0;
    } else if (r) {
        fprintf(stderr, "no user with email %s\n", trimmed);
    }
    if (r) db_result_free(r);
    db_release(conn);
    free(email);
    return rc;
}

int main(int argc, char **argv) {
#ifdef __GLIBC__
    /* Argon2 allocates ARGON2_MEMORY_KIB per hash. glibc's default raises the mmap
     * threshold after the first such block is freed, so later ones come from the
     * per-thread arenas and stay resident: with many worker threads that is up to
     * one Argon2 block per arena (OOM under a 1 GiB limit in the load test). A fixed
     * threshold keeps large blocks on mmap, returned to the OS on free. */
    mallopt(M_MMAP_THRESHOLD, 1024 * 1024);
#endif
    const char *cmd = argc > 1 ? argv[1] : "serve";
    bool serve = strcmp(cmd, "serve") == 0;
    bool migrate = strcmp(cmd, "migrate") == 0;
    bool admin = strcmp(cmd, "make-admin") == 0;
    if (!(serve || migrate || (admin && argc == 3))) return usage(argv[0]);
    if (!config_load()) return 1;

    /* By default one DB connection per worker; DB_POOL_SIZE can cap it (waits show in Server-Timing). */
    /* Commands always talk to the primary; only `serve` reads from replicas. */
    if (!db_pool_init(g_config.database_url, serve ? g_config.database_read_url : NULL,
                      serve ? g_config.db_pool_size : 1))
        return 1;
    if (admin) {
        int rc = make_admin(argv[2]);
        db_pool_close();
        return rc;
    }

    db_conn_t *conn = db_acquire();
    bool migrated = db_migrate(conn);
    db_release(conn);
    if (!migrated) {
        log_error("migrations failed");
        db_pool_close();
        return 1;
    }

    int rc = 0;
    if (serve) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        if (g_config.debug) log_info("DEBUG mode is on; do not use in production");
        rc = server_run(g_config.host, g_config.port, g_config.workers, app_handle);
        mailer_wait();
        curl_global_cleanup();
    }
    db_pool_close();
    return rc;
}
