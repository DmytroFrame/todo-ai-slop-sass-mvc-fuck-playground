// Password hashing (spec/README.md §2): Argon2id PHC strings with a 16-byte salt and
// a 32-byte hash; Django-style pbkdf2_sha256 hashes are verified and upgraded.
// Hashing runs on libuv's thread pool; at most HASH_CONCURRENCY at a time, since each
// Argon2 run allocates ARGON2_MEMORY_KIB.

import crypto from "node:crypto";
import { promisify } from "node:util";
import { timed } from "../http/context";

export interface Argon2Params {
  memoryKib: number;
  iterations: number;
  parallelism: number;
}

export interface Verification {
  valid: boolean;
  needsRehash: boolean;
}

type Argon2Fn = (
  algorithm: "argon2id",
  params: { message: string; nonce: Buffer; parallelism: number; tagLength: number; memory: number; passes: number },
) => Promise<Buffer>;
const argon2 = promisify((crypto as unknown as { argon2: Function }).argon2) as Argon2Fn;
const pbkdf2 = promisify(crypto.pbkdf2);

const b64 = (b: Buffer) => b.toString("base64").replace(/=+$/, "");
const PHC = /^\$argon2id\$v=19\$m=(\d+),t=(\d+),p=(\d+)\$([A-Za-z0-9+/]+)\$([A-Za-z0-9+/]+)$/;

/** Counting semaphore: run() waits for a free slot. */
export class Semaphore {
  private waiting: (() => void)[] = [];
  private busy = 0;

  constructor(private readonly slots: number) {}

  async run<T>(fn: () => Promise<T>): Promise<T> {
    if (this.busy >= this.slots) await new Promise<void>((r) => this.waiting.push(r));
    else this.busy++;
    try {
      return await fn();
    } finally {
      const next = this.waiting.shift();
      if (next) next(); // hand the slot over
      else this.busy--;
    }
  }
}

export class PasswordHasher {
  private readonly slots: Semaphore;
  private dummy: Promise<string> | null = null;

  constructor(
    private readonly params: Argon2Params,
    concurrency: number,
  ) {
    this.slots = new Semaphore(concurrency);
  }

  private derive(password: string, salt: Buffer, p: Argon2Params, length: number) {
    return argon2("argon2id", {
      message: password,
      nonce: salt,
      parallelism: p.parallelism,
      tagLength: length,
      memory: p.memoryKib,
      passes: p.iterations,
    });
  }

  /** Timed as `hash` in Server-Timing, including the wait for a slot. */
  hash(password: string): Promise<string> {
    return timed("hash", () =>
      this.slots.run(async () => {
        const salt = crypto.randomBytes(16);
        const p = this.params;
        const tag = await this.derive(password, salt, p, 32);
        return `$argon2id$v=19$m=${p.memoryKib},t=${p.iterations},p=${p.parallelism}$${b64(salt)}$${b64(tag)}`;
      }),
    );
  }

  /** Verify against `encoded`, or against a dummy hash when null, so the time spent
   * doesn't reveal whether an account exists. */
  async verify(password: string, encoded: string | null): Promise<Verification> {
    const target = encoded ?? (await (this.dummy ??= this.hash("not-a-real-password")));
    return timed("hash", () => this.slots.run(() => this.check(password, target)));
  }

  private async check(password: string, encoded: string): Promise<Verification> {
    if (encoded.startsWith("pbkdf2_sha256$")) return { valid: await verifyPbkdf2(password, encoded), needsRehash: true };
    const m = PHC.exec(encoded);
    if (!m) return { valid: false, needsRehash: false };
    const p = { memoryKib: Number(m[1]), iterations: Number(m[2]), parallelism: Number(m[3]) };
    const salt = Buffer.from(m[4]!, "base64");
    const expected = Buffer.from(m[5]!, "base64");
    if (p.memoryKib < 8 * p.parallelism || p.iterations < 1 || expected.length < 4 || salt.length < 8) {
      return { valid: false, needsRehash: false };
    }
    const tag = await this.derive(password, salt, p, expected.length);
    const valid = crypto.timingSafeEqual(tag, expected);
    const own = this.params;
    const needsRehash = p.memoryKib !== own.memoryKib || p.iterations !== own.iterations || p.parallelism !== own.parallelism;
    return { valid, needsRehash };
  }
}

/** Django's pbkdf2_sha256$<iterations>$<salt>$<base64 hash>. */
async function verifyPbkdf2(password: string, encoded: string): Promise<boolean> {
  const parts = encoded.split("$");
  if (parts.length !== 4) return false;
  const [, iterText, salt, expected] = parts as [string, string, string, string];
  if (!/^\d+$/.test(iterText)) return false;
  const iterations = Number(iterText);
  if (iterations < 1 || iterations > 100_000_000) return false;
  const derived = await pbkdf2(password, salt, iterations, 32, "sha256");
  const want = Buffer.from(expected, "base64");
  return want.length === derived.length && crypto.timingSafeEqual(derived, want);
}
