import type { components } from "./schema";

type ErrorBody = components["schemas"]["Error"];
export type ErrorCode = NonNullable<ErrorBody["code"]>;

/** An API error response, thrown so TanStack Query and forms can handle it uniformly. */
export class ApiError extends Error {
  readonly status: number;
  readonly code: ErrorCode | undefined;
  readonly fields: Record<string, string[]>;
  readonly unknownFields: string[];
  readonly retryAfter: number | undefined;

  constructor(status: number, body: Partial<ErrorBody> | undefined, retryAfter?: number) {
    super(body?.error ?? `HTTP ${status}`);
    this.name = "ApiError";
    this.status = status;
    this.code = body?.code;
    this.fields = body?.fields && !Array.isArray(body.fields) ? body.fields : {};
    this.unknownFields = Array.isArray(body?.fields) ? body.fields : [];
    this.retryAfter = retryAfter;
  }

  fieldError(field: string): string | undefined {
    return this.fields[field]?.[0];
  }
}

export class NetworkError extends Error {
  constructor() {
    super("Network error");
    this.name = "NetworkError";
  }
}

interface FetchResult<T> {
  data?: T;
  error?: unknown;
  response: Response;
}

/** Turn an openapi-fetch result into data or a thrown ApiError. */
export function unwrap<T>(result: FetchResult<T>): T {
  if (result.response.ok) return result.data as T;
  const retry = Number(result.response.headers.get("Retry-After"));
  throw new ApiError(
    result.response.status,
    result.error as Partial<ErrorBody> | undefined,
    Number.isFinite(retry) && retry > 0 ? retry : undefined,
  );
}
