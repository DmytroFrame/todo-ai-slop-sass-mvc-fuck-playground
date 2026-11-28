import { describe, expect, test } from "bun:test";
import { expand } from "../src/core/db/dialect";
import { likePattern, paging, parseId } from "../src/core/http/params";
import { RateLimiter } from "../src/core/http/ratelimit";
import { signAccessToken, verifyAccessToken } from "../src/core/security/jwt";
import { PasswordHasher, Semaphore } from "../src/core/security/passwords";
import * as validate from "../src/core/validation";
import { statusCondition } from "../src/modules/todos/model";

const SECRET = "0123456789abcdef0123456789abcdef";
const now = () => Math.floor(Date.now() / 1000);

describe("sql dialect", () => {
  test("postgres", () => {
    expect(expand("SELECT @NOW", "postgres")).toBe("SELECT now()");
    expect(expand("@TS(@PLUS(s.last_used_at, '365 days'))", "postgres")).toBe(
      `to_char((((s.last_used_at) + interval '365 days')) AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"')`,
    );
    expect(expand("x @ILIKE($2) AND '@NOW'", "postgres")).toBe("x ILIKE $2 AND '@NOW'");
    expect(expand("@INT($1) = 0 @FOR_UPDATE", "postgres")).toBe("($1)::bigint = 0 FOR UPDATE");
  });

  test("sqlite", () => {
    expect(expand("x @ILIKE($1) @FOR_UPDATE", "sqlite")).toBe("x LIKE $1 ESCAPE '\\' ");
    expect(expand("@AGO('60 seconds')", "sqlite")).toBe("strftime('%Y-%m-%d %H:%M:%f', 'now', '-60 seconds')");
    expect(() => expand("@NOPE(1)", "sqlite")).toThrow();
  });
});

describe("validation", () => {
  test("emails", () => {
    expect(validate.email("  Alice@Example.COM ")).toEqual({ ok: "alice@example.com" });
    for (const bad of ["no-at-sign", "a@b", "a b@example.com", "a@@example.com", "@example.com", "a@example..com", "a@.com"]) {
      expect("error" in validate.email(bad)).toBe(true);
    }
  });

  test("passwords", () => {
    expect(validate.password("short")).not.toBeNull();
    expect(validate.password("1234567890")).not.toBeNull();
    expect(validate.password("PassWord")).not.toBeNull();
    expect(validate.password("xxalicexx99", "alice@example.com")).not.toBeNull();
    expect(validate.password("Sup3r-secret-pass", "alice@example.com")).toBeNull();
  });

  test("dates", () => {
    expect(validate.date("2024-02-29")).toBe(true);
    for (const bad of ["2023-02-29", "2024-13-01", "2024-1-01", "abcd-ef-gh", "2024-00-10", "0000-01-01"]) {
      expect(validate.date(bad)).toBe(false);
    }
  });
});

describe("http helpers", () => {
  test("ids, paging, LIKE escaping, status filter", () => {
    expect(parseId("42")).toBe(42);
    for (const bad of ["0", "-1", "abc", "1.5", undefined]) expect(() => parseId(bad)).toThrow();
    expect(paging({ limit: "500", offset: "-3" })).toEqual({ limit: 100, offset: 0 });
    expect(() => paging({ limit: "x" })).toThrow();
    expect(likePattern("100%_a\\b")).toBe("%100\\%\\_a\\\\b%");
    expect(statusCondition("x' OR 1=1 --")).toBeNull();
  });

  test("fixed-window rate limit", () => {
    const rl = new RateLimiter();
    for (let i = 0; i < 3; i++) expect(rl.check("a", 3, 120)).toBeNull();
    expect(rl.check("a", 3, 130)).toBe(50);
    expect(rl.check("b", 3, 130)).toBeNull();
    expect(rl.check("a", 3, 180)).toBeNull();
    expect(rl.check("a", 0, 180)).toBeNull();
  });
});

describe("jwt", () => {
  test("roundtrip and rejections", () => {
    expect(verifyAccessToken(signAccessToken(42, 3, now(), 60, SECRET), SECRET, now())).toEqual({ userId: 42, sessionId: 3 });
    expect(verifyAccessToken(signAccessToken(1, 1, now() - 120, 60, SECRET), SECRET, now())).toBeNull();
    expect(verifyAccessToken(signAccessToken(1, 1, now(), 60, SECRET), "another-secret-another-secret-xx", now())).toBeNull();
    const [h, , s] = signAccessToken(1, 1, now(), 60, SECRET).split(".");
    const forged = Buffer.from(JSON.stringify({ sub: "2", sid: "1", iat: 0, exp: now() + 60, typ: "access" })).toString("base64url");
    expect(verifyAccessToken(`${h}.${forged}.${s}`, SECRET, now())).toBeNull();
  });
});

describe("passwords", () => {
  const fast = new PasswordHasher({ memoryKib: 64, iterations: 1, parallelism: 1 }, 2);

  test("argon2id roundtrip with a 16-byte salt", async () => {
    const hash = await fast.hash("s3cret-pass");
    expect(hash.startsWith("$argon2id$v=19$m=64,t=1,p=1$")).toBe(true);
    expect(Buffer.from(hash.split("$")[4]!, "base64")).toHaveLength(16);
    expect(await fast.verify("s3cret-pass", hash)).toEqual({ valid: true, needsRehash: false });
    expect((await fast.verify("s3cret-pasS", hash)).valid).toBe(false);
  });

  test("matches the OpenSSL reference vector, interchangeable with the other backends", async () => {
    const spec = new PasswordHasher({ memoryKib: 19456, iterations: 2, parallelism: 1 }, 1);
    const reference = "$argon2id$v=19$m=19456,t=2,p=1$c29tZXNhbHRzb21lc2FsdA$K13EBUiG7JV+9ZxztmHFTdb7J0WQsnj2V8bZaqyPptE";
    expect(await spec.verify("password", reference)).toEqual({ valid: true, needsRehash: false });
    expect((await fast.verify("password", reference)).needsRehash).toBe(true);
  });

  test("legacy pbkdf2 is accepted and flagged for rehash", async () => {
    const legacy = "pbkdf2_sha256$1000$salt$" + Buffer.from(
      await crypto.subtle.deriveBits(
        { name: "PBKDF2", hash: "SHA-256", salt: new TextEncoder().encode("salt"), iterations: 1000 },
        await crypto.subtle.importKey("raw", new TextEncoder().encode("hunter22"), "PBKDF2", false, ["deriveBits"]),
        256,
      ),
    ).toString("base64");
    expect(await fast.verify("hunter22", legacy)).toEqual({ valid: true, needsRehash: true });
    expect((await fast.verify("hunter23", legacy)).valid).toBe(false);
  });

  test("semaphore bounds concurrency", async () => {
    const sem = new Semaphore(2);
    let running = 0;
    let peak = 0;
    await Promise.all(
      Array.from({ length: 6 }, () =>
        sem.run(async () => {
          peak = Math.max(peak, ++running);
          await Bun.sleep(5);
          running--;
        }),
      ),
    );
    expect(peak).toBe(2);
  });
});
