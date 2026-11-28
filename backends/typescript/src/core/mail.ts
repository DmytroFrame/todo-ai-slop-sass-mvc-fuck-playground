// Outgoing email: printed to stderr (EMAIL_BACKEND=console, in the layout the
// conformance suite reads, spec/README.md §8) or sent over SMTP in the background.

import nodemailer, { type Transporter } from "nodemailer";
import type { Config } from "../config";
import type { Logger } from "./log";

export interface Mailer {
  readonly siteName: string;
  /** Queue an email; returns at once, failures are logged. */
  send(to: string, subject: string, body: string): void;
  /** Wait for queued emails (graceful shutdown). */
  drain(): Promise<void>;
}

class ConsoleMailer implements Mailer {
  constructor(
    readonly siteName: string,
    private readonly from: string,
  ) {}

  send(to: string, subject: string, body: string) {
    process.stderr.write(`----- email -----\nTo: <${to}>\nFrom: ${this.from}\nSubject: ${subject}\n\n${body}\n-----------------\n`);
  }

  async drain() {}
}

class SmtpMailer implements Mailer {
  private readonly pending = new Set<Promise<unknown>>();
  private readonly transport: Transporter;

  constructor(
    readonly siteName: string,
    private readonly from: string,
    config: Config,
    private readonly log: Logger,
  ) {
    const url = new URL(config.smtpUrl!);
    this.transport = nodemailer.createTransport({
      host: url.hostname,
      port: Number(url.port || (url.protocol === "smtps:" ? 465 : 587)),
      secure: url.protocol === "smtps:",
      ignoreTLS: !config.smtpTls,
      requireTLS: config.smtpTls && url.protocol !== "smtps:",
      auth: config.smtpUser ? { user: config.smtpUser, pass: config.smtpPassword ?? "" } : undefined,
      pool: true,
    });
  }

  send(to: string, subject: string, body: string) {
    const job = this.transport
      .sendMail({ from: this.from, to, subject, text: body })
      .then(() => this.log.info({ to }, "mailer: sent email"))
      .catch((err: Error) => this.log.error({ to, err: err.message }, "mailer: sending failed"))
      .finally(() => this.pending.delete(job));
    this.pending.add(job);
  }

  async drain() {
    await Promise.all(this.pending);
    this.transport.close();
  }
}

export function createMailer(config: Config, log: Logger): Mailer {
  return config.emailBackend === "smtp"
    ? new SmtpMailer(config.siteName, config.emailFrom, config, log)
    : new ConsoleMailer(config.siteName, config.emailFrom);
}
