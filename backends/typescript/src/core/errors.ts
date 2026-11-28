// JSON error responses: {"error": "...", "code": "...", "fields": {...}} (spec/api/openapi.yaml, Error).

import { addHeader, json, type Reply, type ReplyHeaders } from "./http/reply";

export type ErrorCode =
  | "email_not_verified"
  | "plan_limit_reached"
  | "invalid_token"
  | "already_verified"
  | "admin_required"
  | "csrf_check_failed";

export class ApiError extends Error {
  readonly headers: ReplyHeaders = {};
  readonly extra: Record<string, unknown> = {};

  constructor(
    readonly status: number,
    message: string,
    readonly code?: ErrorCode,
  ) {
    super(message);
  }

  static notFound() {
    return new ApiError(404, "Not found.");
  }

  static unauthorized(message = "Invalid or missing access token.") {
    return new ApiError(401, message).header("WWW-Authenticate", "Bearer");
  }

  static internal() {
    return new ApiError(500, "Internal server error.");
  }

  /** 400 with errors for one field. */
  static field(field: string, message: string) {
    return new FieldErrors().add(field, message).toError();
  }

  header(name: string, value: string) {
    addHeader(this.headers, name, value);
    return this;
  }

  with(key: string, value: unknown) {
    this.extra[key] = value;
    return this;
  }

  withStatus(status: number) {
    const copy = new ApiError(status, this.message, this.code);
    for (const [k, v] of Object.entries(this.headers)) copy.headers[k] = Array.isArray(v) ? [...v] : v;
    Object.assign(copy.extra, this.extra);
    return copy;
  }

  toReply(): Reply {
    const body: Record<string, unknown> = { error: this.message };
    if (this.code) body.code = this.code;
    Object.assign(body, this.extra);
    return json(body, this.status, this.headers);
  }
}

/** Collects validation errors for several fields, reported together. */
export class FieldErrors {
  private readonly fields: Record<string, string[]> = {};

  add(field: string, message: string) {
    (this.fields[field] ??= []).push(message);
    return this;
  }

  has(field: string) {
    return field in this.fields;
  }

  toError() {
    return new ApiError(400, "Invalid data.").with("fields", this.fields);
  }

  /** Throws if any field failed. */
  check() {
    if (Object.keys(this.fields).length) throw this.toError();
  }
}
