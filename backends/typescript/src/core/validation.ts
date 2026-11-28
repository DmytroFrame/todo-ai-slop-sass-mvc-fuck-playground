// Input rules shared by the modules (spec/README.md §3). Lengths count code points.

export const length = (s: string) => [...s].length;

const COMMON_PASSWORDS = new Set([
  "password", "password1", "password123", "12345678", "123456789", "1234567890", "qwerty123",
  "qwertyuiop", "iloveyou", "11111111", "abc12345", "letmein1", "welcome1", "admin123",
  "passw0rd", "sunshine", "football", "baseball",
]);

const INVALID_EMAIL = "Enter a valid email address.";
const FORBIDDEN_IN_EMAIL = /[\s\p{Cc}<>()[\]\\,;:"]/u;

/** The normalized (trimmed, lowercased) address, or an error message. */
export function email(raw: string): { ok: string } | { error: string } {
  const value = raw.trim().toLowerCase();
  const n = length(value);
  if (n < 3 || n > 254 || FORBIDDEN_IN_EMAIL.test(value)) return { error: INVALID_EMAIL };
  const at = value.indexOf("@");
  if (at <= 0 || value.indexOf("@", at + 1) >= 0) return { error: INVALID_EMAIL };
  const domain = value.slice(at + 1);
  const dot = domain.lastIndexOf(".");
  if (domain.includes("..") || dot <= 0 || dot === domain.length - 1) return { error: INVALID_EMAIL };
  return { ok: value };
}

/** An error message, or null when the password is acceptable. */
export function password(value: string, address?: string): string | null {
  const n = length(value);
  if (n < 8) return "Password must contain at least 8 characters.";
  if (n > 1024) return "Password is too long.";
  if (/^\d+$/.test(value)) return "Password can't be entirely numeric.";
  if (COMMON_PASSWORDS.has(value.toLowerCase())) return "This password is too common.";
  if (address) {
    const local = (address.split("@")[0] ?? address).toLowerCase();
    const lower = value.toLowerCase();
    if ((length(local) >= 4 && lower.includes(local)) || lower === address.toLowerCase()) {
      return "Password is too similar to the email address.";
    }
  }
  return null;
}

/** Strict YYYY-MM-DD with a real calendar date. */
export function date(s: string): boolean {
  const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(s);
  if (!m) return false;
  const [y, mo, d] = [Number(m[1]), Number(m[2]), Number(m[3])];
  if (y < 1 || mo < 1 || mo > 12 || d < 1) return false;
  const leap = (y % 4 === 0 && y % 100 !== 0) || y % 400 === 0;
  const days = [31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31][mo - 1]!;
  return d <= days;
}
