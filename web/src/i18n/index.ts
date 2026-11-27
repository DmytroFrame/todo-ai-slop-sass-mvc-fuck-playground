import { createSignal } from "solid-js";

import { ApiError, NetworkError } from "~/api/errors";
import { readStorage, writeStorage } from "~/lib/storage";

import { type MessageKey, type Messages, en } from "./en";
import { uk } from "./uk";

export type Locale = "uk" | "en";
export const LOCALES: { code: Locale; label: string }[] = [
  { code: "uk", label: "Українська" },
  { code: "en", label: "English" },
];
const DICTIONARIES: Record<Locale, Messages> = { uk, en };
const LOCALE_KEY = "taskly.locale";

function initialLocale(): Locale {
  const saved = readStorage(LOCALE_KEY);
  if (saved === "uk" || saved === "en") return saved;
  const browser = typeof navigator !== "undefined" ? navigator.language.toLowerCase() : "en";
  return browser.startsWith("uk") ? "uk" : "en";
}

const [locale, setLocaleSignal] = createSignal<Locale>(initialLocale());
export { locale };

export function setLocale(next: Locale): void {
  writeStorage(LOCALE_KEY, next);
  setLocaleSignal(next);
  document.documentElement.lang = next;
}

// eslint-disable-next-line solid/reactivity -- one-off sync at startup; setLocale() keeps it updated
if (typeof document !== "undefined") document.documentElement.lang = locale();

type Vars = Record<string, string | number>;

function interpolate(template: string, vars?: Vars): string {
  if (!vars) return template;
  return template.replace(/\{(\w+)\}/g, (match, name: string) => (name in vars ? String(vars[name]) : match));
}

/** Translate a key; reactive (re-runs when the locale changes). */
export function t(key: MessageKey, vars?: Vars): string {
  return interpolate(DICTIONARIES[locale()][key], vars);
}

type PluralBase<K = MessageKey> = K extends `${infer B}.${"one" | "few" | "many" | "other"}` ? B : never;

/** Plural-aware translation: tp("todos.count", 5) → "5 задач". */
export function tp(base: PluralBase, n: number, vars?: Vars): string {
  const category = new Intl.PluralRules(locale()).select(n);
  const form = (["one", "few", "many", "other"].includes(category) ? category : "other") as
    "one" | "few" | "many" | "other";
  return t(`${base}.${form}` as MessageKey, { n, ...vars });
}

export function formatDate(
  iso: string,
  options: Intl.DateTimeFormatOptions = { dateStyle: "medium" },
): string {
  // Date-only strings are calendar dates: format them in UTC so they don't shift by timezone.
  const dateOnly = /^\d{4}-\d{2}-\d{2}$/.test(iso);
  const date = new Date(dateOnly ? `${iso}T00:00:00Z` : iso);
  return new Intl.DateTimeFormat(locale(), { ...options, ...(dateOnly ? { timeZone: "UTC" } : {}) }).format(
    date,
  );
}

// The API speaks English; map its known messages and codes to translation keys.
const SERVER_MESSAGES: Record<string, MessageKey> = {
  "Invalid email or password.": "errors.invalidCredentials",
  "An account with this email already exists.": "errors.emailTaken",
  "Enter a valid email address.": "errors.invalidEmail",
  "Password must contain at least 8 characters.": "errors.passwordShort",
  "Password can't be entirely numeric.": "errors.passwordNumeric",
  "This password is too common.": "errors.passwordCommon",
  "Password is too similar to the email address.": "errors.passwordSimilar",
  "Password is too long.": "errors.passwordLong",
  "This field is required.": "errors.required",
  "Incorrect password.": "errors.incorrectPassword",
  "Ensure this field has at most 150 characters.": "errors.tooLong150",
  "Ensure this field has at most 200 characters.": "errors.tooLong200",
  "This link is invalid or has expired.": "errors.invalidLink",
  "Enter a valid date (YYYY-MM-DD).": "errors.invalidDate",
  "Name must be 1-100 characters.": "errors.tokenName",
  "Please wait before requesting another email.": "errors.waitForEmail",
  "Your email is already confirmed.": "errors.alreadyVerified",
  "Confirm your email address first.": "errors.emailNotVerified",
  "Not found.": "errors.notFound",
  // Plan features
  "Up to 50 tasks": "plans.feature.tasks50",
  "Unlimited tasks": "plans.feature.tasksUnlimited",
  "1 API token": "plans.feature.token1",
  "10 API tokens": "plans.feature.tokens10",
  "Priorities & due dates": "plans.feature.priorities",
  "Priority support": "plans.feature.support",
};

export function translateServerMessage(message: string): string {
  const key = SERVER_MESSAGES[message];
  return key ? t(key) : message;
}

/** A user-facing message for any error thrown by the API layer. */
export function errorMessage(error: unknown): string {
  if (error instanceof NetworkError) return t("errors.network");
  if (!(error instanceof ApiError)) return t("errors.generic");
  if (error.status === 429) return t("errors.rateLimited", { seconds: error.retryAfter ?? 60 });
  if (error.code === "plan_limit_reached") return t("errors.planLimit");
  if (error.status >= 500) return t("errors.generic");
  return translateServerMessage(error.message);
}

/** Translated field error, if any. */
export function fieldError(error: unknown, field: string): string | undefined {
  if (!(error instanceof ApiError)) return undefined;
  const message = error.fieldError(field);
  return message ? translateServerMessage(message) : undefined;
}
