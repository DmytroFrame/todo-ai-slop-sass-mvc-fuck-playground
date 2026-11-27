//! Plain-text email via SMTP (lettre) or, in development, printed to stderr.
//! Sends run as background tasks; `wait` drains them on shutdown.

use lettre::message::Mailbox;
use lettre::message::header::ContentType;
use lettre::transport::smtp::authentication::Credentials;
use lettre::{AsyncSmtpTransport, AsyncTransport, Message, Tokio1Executor};
use tokio_util::task::TaskTracker;

use crate::config::{Config, EmailBackend};

enum Transport {
    Console,
    Smtp(AsyncSmtpTransport<Tokio1Executor>),
}

pub struct Mailer {
    transport: Transport,
    from: Mailbox,
    site_name: String,
    tasks: TaskTracker,
}

impl Mailer {
    pub fn new(config: &Config) -> Result<Mailer, String> {
        let from_addr = config.email_from.parse().map_err(|e| format!("EMAIL_FROM: {e}"))?;
        let from = Mailbox::new(Some(config.site_name.clone()), from_addr);
        let transport = match config.email_backend {
            EmailBackend::Console => Transport::Console,
            EmailBackend::Smtp => {
                let mut url = config.smtp_url.clone().unwrap_or_default();
                // smtp:// + SMTP_TLS means STARTTLS is mandatory.
                if config.smtp_tls && url.starts_with("smtp://") && !url.contains("tls=") {
                    url.push_str(if url.contains('?') {
                        "&tls=required"
                    } else {
                        "?tls=required"
                    });
                }
                let mut builder =
                    AsyncSmtpTransport::<Tokio1Executor>::from_url(&url).map_err(|e| format!("SMTP_URL: {e}"))?;
                if let (Some(user), Some(pass)) = (&config.smtp_user, &config.smtp_password) {
                    builder = builder.credentials(Credentials::new(user.clone(), pass.clone()));
                }
                Transport::Smtp(builder.build())
            }
        };
        Ok(Mailer {
            transport,
            from,
            site_name: config.site_name.clone(),
            tasks: TaskTracker::new(),
        })
    }

    pub fn site_name(&self) -> &str {
        &self.site_name
    }

    /// Queue an email; returns immediately. Failures are logged.
    pub fn send(&self, to: &str, subject: String, body: String) {
        let to_mailbox: Mailbox = match to.parse() {
            Ok(m) => m,
            Err(e) => {
                tracing::error!("mailer: invalid recipient {to:?}: {e}");
                return;
            }
        };
        let message = match Message::builder()
            .from(self.from.clone())
            .to(to_mailbox)
            .subject(subject.clone())
            .header(ContentType::TEXT_PLAIN)
            .body(body.clone())
        {
            Ok(m) => m,
            Err(e) => {
                tracing::error!("mailer: cannot build message: {e}");
                return;
            }
        };

        match &self.transport {
            Transport::Console => {
                // Same layout as the C API, so tests can scrape links from the log.
                eprintln!(
                    "----- email -----\nTo: <{to}>\nFrom: {}\nSubject: {subject}\n\n{body}\n-----------------",
                    self.from
                );
            }
            Transport::Smtp(smtp) => {
                let smtp = smtp.clone();
                let to = to.to_owned();
                self.tasks.spawn(async move {
                    match smtp.send(message).await {
                        Ok(_) => tracing::info!("mailer: sent email to {to}"),
                        Err(e) => tracing::error!("mailer: sending to {to} failed: {e}"),
                    }
                });
            }
        }
    }

    pub async fn wait(&self) {
        self.tasks.close();
        self.tasks.wait().await;
    }
}
