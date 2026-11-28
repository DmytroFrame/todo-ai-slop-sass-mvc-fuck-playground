// Strict JSON request bodies, like the other backends: an empty body is {}, any
// other body must be a JSON object sent as application/json, and unknown keys fail.

import { ApiError } from "../errors";

export class JsonBody {
  constructor(private readonly data: Record<string, unknown>) {}

  /** Parse the raw body text the adapter captured (src/adapters). */
  static parse(raw: string, contentType: string | null): JsonBody {
    if (raw === "") return new JsonBody({});
    if (!(contentType ?? "").startsWith("application/json")) {
      throw new ApiError(415, "Content-Type must be application/json.");
    }
    let value: unknown;
    try {
      value = JSON.parse(raw);
    } catch {
      throw new ApiError(400, "Request body must be valid JSON.");
    }
    if (value === null || typeof value !== "object" || Array.isArray(value)) {
      throw new ApiError(400, "Request body must be a JSON object.");
    }
    return new JsonBody(value as Record<string, unknown>);
  }

  /** Reject keys outside `allowed`. */
  allow(...allowed: string[]): this {
    const unknown = Object.keys(this.data).filter((k) => !allowed.includes(k));
    if (unknown.length) throw new ApiError(400, "Unknown fields.").with("fields", unknown);
    return this;
  }

  has(key: string) {
    return Object.hasOwn(this.data, key);
  }

  get(key: string): unknown {
    return this.has(key) ? this.data[key] : undefined;
  }

  /** A string field; undefined when absent or null. */
  str(key: string): string | undefined {
    const v = this.get(key);
    if (v === undefined || v === null) return undefined;
    if (typeof v !== "string") throw ApiError.field(key, "Must be a string.");
    if (v.includes("\0")) throw ApiError.field(key, "Null characters are not allowed.");
    return v;
  }

  requiredStr(key: string): string {
    const v = this.str(key);
    if (v === undefined) throw ApiError.field(key, "This field is required.");
    return v;
  }
}
