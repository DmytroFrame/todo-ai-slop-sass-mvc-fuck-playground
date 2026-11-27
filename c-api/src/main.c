#include <curl/curl.h>
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "config.h"
#include "db.h"
#include "mailer.h"
#include "server.h"
#include "util.h"

static void usage(const char *prog) {
    fprintf(stderr,
            "usage: %s [serve|migrate]\n"
            "  serve    apply migrations and start the HTTP server (default)\n"
            "  migrate  apply database migrations and exit\n",
            prog);
}

int main(int argc, char **argv) {
    const char *cmd = argc > 1 ? argv[1] : "serve";
    if (strcmp(cmd, "serve") != 0 && strcmp(cmd, "migrate") != 0) {
        usage(argv[0]);
        return 2;
    }
    if (!config_load()) return 1;
    curl_global_init(CURL_GLOBAL_DEFAULT);

    /* One DB connection per worker, so a worker never waits for the pool. */
    if (!db_pool_init(g_config.database_url, strcmp(cmd, "migrate") == 0 ? 1 : g_config.workers)) {
        return 1;
    }
    PGconn *conn = db_acquire();
    bool migrated = db_migrate(conn);
    db_release(conn);
    if (!migrated) {
        log_error("migrations failed");
        db_pool_close();
        return 1;
    }

    int rc = 0;
    if (strcmp(cmd, "serve") == 0) {
        if (g_config.debug) log_info("DEBUG mode is on; do not use in production");
        rc = server_run(g_config.host, g_config.port, g_config.workers, app_handle);
        mailer_wait();
    }

    db_pool_close();
    curl_global_cleanup();
    return rc;
}
