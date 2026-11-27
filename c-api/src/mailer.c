#include "mailer.h"

#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "config.h"
#include "crypto.h"
#include "util.h"

typedef struct {
    char *to;
    char *payload; /* full RFC 5322 message */
    size_t offset;
} mail_job_t;

static pthread_mutex_t inflight_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t inflight_done = PTHREAD_COND_INITIALIZER;
static int inflight;

static size_t read_payload(char *ptr, size_t size, size_t nmemb, void *userdata) {
    mail_job_t *job = userdata;
    size_t room = size * nmemb;
    size_t left = strlen(job->payload) - job->offset;
    size_t n = left < room ? left : room;
    memcpy(ptr, job->payload + job->offset, n);
    job->offset += n;
    return n;
}

static void send_smtp(mail_job_t *job) {
    CURL *curl = curl_easy_init();
    if (!curl) {
        log_error("mailer: curl_easy_init failed");
        return;
    }
    char *from = xasprintf("<%s>", g_config.email_from);
    char *rcpt = xasprintf("<%s>", job->to);
    struct curl_slist *recipients = curl_slist_append(NULL, rcpt);

    curl_easy_setopt(curl, CURLOPT_URL, g_config.smtp_url);
    if (g_config.smtp_tls) curl_easy_setopt(curl, CURLOPT_USE_SSL, (long)CURLUSESSL_ALL);
    if (g_config.smtp_user) curl_easy_setopt(curl, CURLOPT_USERNAME, g_config.smtp_user);
    if (g_config.smtp_password) curl_easy_setopt(curl, CURLOPT_PASSWORD, g_config.smtp_password);
    curl_easy_setopt(curl, CURLOPT_MAIL_FROM, from);
    curl_easy_setopt(curl, CURLOPT_MAIL_RCPT, recipients);
    curl_easy_setopt(curl, CURLOPT_READFUNCTION, read_payload);
    curl_easy_setopt(curl, CURLOPT_READDATA, job);
    curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    CURLcode rc = curl_easy_perform(curl);
    if (rc != CURLE_OK) log_error("mailer: sending to %s failed: %s", job->to, curl_easy_strerror(rc));
    else log_info("mailer: sent email to %s", job->to);

    curl_slist_free_all(recipients);
    curl_easy_cleanup(curl);
    free(from);
    free(rcpt);
}

static void *mail_thread(void *arg) {
    mail_job_t *job = arg;
    if (strcmp(g_config.email_backend, "smtp") == 0) {
        send_smtp(job);
    } else {
        fprintf(stderr, "----- email -----\n%s\n-----------------\n", job->payload);
    }
    free(job->to);
    free(job->payload);
    free(job);

    pthread_mutex_lock(&inflight_mutex);
    inflight--;
    pthread_cond_broadcast(&inflight_done);
    pthread_mutex_unlock(&inflight_mutex);
    return NULL;
}

void mailer_send(const char *to, const char *subject, const char *body) {
    /* Addresses are validated on signup; still refuse header injection outright. */
    if (strpbrk(to, "\r\n<>") || strpbrk(subject, "\r\n")) {
        log_error("mailer: refusing to send, invalid header characters");
        return;
    }

    char date[64];
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(date, sizeof date, "%a, %d %b %Y %H:%M:%S +0000", &tm);
    unsigned char rnd[12];
    crypto_random(rnd, sizeof rnd);
    char *msgid = base64url_encode(rnd, sizeof rnd);
    const char *domain = strchr(g_config.email_from, '@');

    mail_job_t *job = xcalloc(1, sizeof *job);
    job->to = xstrdup(to);
    job->payload = xasprintf(
        "Date: %s\r\n"
        "To: <%s>\r\n"
        "From: %s <%s>\r\n"
        "Message-ID: <%s%s>\r\n"
        "Subject: %s\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Transfer-Encoding: 8bit\r\n"
        "\r\n"
        "%s\r\n",
        date, to, g_config.site_name, g_config.email_from, msgid, domain ? domain : "@localhost",
        subject, body);
    free(msgid);

    pthread_mutex_lock(&inflight_mutex);
    inflight++;
    pthread_mutex_unlock(&inflight_mutex);

    pthread_t tid;
    if (pthread_create(&tid, NULL, mail_thread, job) != 0) {
        log_error("mailer: cannot start thread");
        mail_thread(job);
        return;
    }
    pthread_detach(tid);
}

void mailer_wait(void) {
    pthread_mutex_lock(&inflight_mutex);
    while (inflight > 0) pthread_cond_wait(&inflight_done, &inflight_mutex);
    pthread_mutex_unlock(&inflight_mutex);
}
