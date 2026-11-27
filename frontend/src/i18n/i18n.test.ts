import { afterEach, describe, expect, it } from "vitest";

import { ApiError, NetworkError } from "~/api/errors";
import { isExpired, jwtExpiry } from "~/lib/jwt";
import { fakeJwt } from "~/test/tokens";

import { en } from "./en";
import { errorMessage, fieldError, formatDate, setLocale, t, tp } from "./index";
import { uk } from "./uk";

const placeholders = (s: string) => [...s.matchAll(/\{(\w+)\}/g)].map((m) => m[1]).sort();

afterEach(() => setLocale("en"));

describe("translations", () => {
  it("every Ukrainian string is non-empty and keeps the English placeholders", () => {
    for (const key of Object.keys(en) as (keyof typeof en)[]) {
      expect(uk[key].trim(), key).not.toBe("");
      expect(placeholders(uk[key]), key).toEqual(placeholders(en[key]));
    }
  });

  it("interpolates and switches locale", () => {
    setLocale("en");
    expect(t("plans.choose", { plan: "Pro" })).toBe("Switch to Pro");
    setLocale("uk");
    expect(t("plans.choose", { plan: "Pro" })).toBe("Перейти на Pro");
    expect(document.documentElement.lang).toBe("uk");
  });

  it("uses Ukrainian plural rules", () => {
    setLocale("uk");
    expect([1, 2, 5, 11, 21, 22, 25].map((n) => tp("todos.count", n))).toEqual([
      "1 задача",
      "2 задачі",
      "5 задач",
      "11 задач",
      "21 задача",
      "22 задачі",
      "25 задач",
    ]);
    setLocale("en");
    expect(tp("todos.count", 1)).toBe("1 task");
    expect(tp("todos.count", 3)).toBe("3 tasks");
  });

  it("formats calendar dates without timezone drift", () => {
    setLocale("en");
    expect(formatDate("2030-01-01", { year: "numeric", month: "2-digit", day: "2-digit" })).toBe(
      "01/01/2030",
    );
  });
});

describe("API error messages", () => {
  it("translates known server messages and codes", () => {
    setLocale("uk");
    expect(errorMessage(new ApiError(401, { error: "Invalid email or password." }))).toBe(
      "Неправильний email або пароль.",
    );
    expect(
      errorMessage(new ApiError(403, { error: "Your Free plan allows…", code: "plan_limit_reached" })),
    ).toMatch(/ліміту/);
    expect(errorMessage(new ApiError(429, { error: "Too many requests, slow down." }, 42))).toMatch(/42/);
    expect(errorMessage(new NetworkError())).toMatch(/сервер/);
    expect(errorMessage(new ApiError(500, { error: "boom" }))).toBe(t("errors.generic"));
  });

  it("exposes translated field errors", () => {
    setLocale("uk");
    const error = new ApiError(400, {
      error: "Invalid data.",
      fields: { email: ["Enter a valid email address."] },
    });
    expect(fieldError(error, "email")).toBe("Введіть коректну адресу email.");
    expect(fieldError(error, "password")).toBeUndefined();
  });

  it("separates unknown-field lists from field errors", () => {
    const error = new ApiError(400, { error: "Unknown fields.", fields: ["admin"] });
    expect(error.unknownFields).toEqual(["admin"]);
    expect(error.fields).toEqual({});
  });
});

describe("jwt", () => {
  it("reads expiry and treats near-expiry as expired", () => {
    expect(jwtExpiry(fakeJwt(1000))).toBe(1000);
    expect(isExpired(fakeJwt(1000), 900)).toBe(false);
    expect(isExpired(fakeJwt(1000), 980)).toBe(true); // within the 30 s skew
    expect(isExpired("garbage", 0)).toBe(true);
    expect(isExpired(null, 0)).toBe(true);
  });
});
