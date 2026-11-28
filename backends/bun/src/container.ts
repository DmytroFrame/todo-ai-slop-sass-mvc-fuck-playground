// Composition root: builds every service once and hands modules what they need.
// Modules depend on these interfaces, not on each other's internals, so a service
// can be replaced (e.g. a Redis rate limiter, another mailer) in one place.

import type { Config } from "./config";
import type { Databases } from "./core/db";
import type { Logger } from "./core/log";
import { createMailer, type Mailer } from "./core/mail";
import { RateLimiter } from "./core/http/ratelimit";
import { PasswordHasher } from "./core/security/passwords";
import { Authenticator } from "./modules/auth/guard";
import { SessionService } from "./modules/sessions/service";
import { UserRepository } from "./modules/users/repository";

export interface Container {
  config: Config;
  log: Logger;
  dbs: Databases;
  users: UserRepository;
  sessions: SessionService;
  auth: Authenticator;
  passwords: PasswordHasher;
  mailer: Mailer;
  limiter: RateLimiter;
}

export function createContainer(config: Config, log: Logger, dbs: Databases): Container {
  const users = new UserRepository();
  return {
    config,
    log,
    dbs,
    users,
    sessions: new SessionService(config),
    auth: new Authenticator(dbs, users, config),
    passwords: new PasswordHasher(config.argon2, config.hashConcurrency),
    mailer: createMailer(config, log),
    limiter: new RateLimiter(),
  };
}
