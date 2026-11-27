#ifndef TASKLY_MAILER_H
#define TASKLY_MAILER_H

/*
 * Send a plain-text email in the background (console or SMTP backend,
 * see config). Returns immediately; delivery failures are logged.
 */
void mailer_send(const char *to, const char *subject, const char *body);

/* Block until queued background sends have finished (used on shutdown). */
void mailer_wait(void);

#endif
