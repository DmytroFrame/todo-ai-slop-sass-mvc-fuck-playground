import { beforeEach, describe, expect, it, vi } from "vitest";

import { accessToken, setAccessToken } from "~/auth/session";
import { anHourAgo, fakeJwt, inOneHour, jsonResponse } from "~/test/tokens";

import { createAuthFetch } from "./client";

type Handler = (request: Request) => Response | Promise<Response>;

/** A fake backend: records requests and answers /auth/refresh with a new token. */
function backend(handler: Handler, refreshed = fakeJwt(inOneHour(), "refreshed")) {
  const requests: Request[] = [];
  const fetchMock = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
    const request = new Request(typeof input === "string" ? new URL(input, location.origin) : input, init);
    requests.push(request);
    if (new URL(request.url).pathname === "/api/v1/auth/refresh") {
      return jsonResponse(200, { access_token: refreshed });
    }
    return handler(request);
  });
  return { fetch: fetchMock as unknown as typeof fetch, requests, refreshed };
}

const paths = (requests: Request[]) => requests.map((r) => new URL(r.url).pathname);

beforeEach(() => {
  setAccessToken(null);
});

describe("authFetch", () => {
  it("attaches the stored access token and the session-mode header", async () => {
    const token = fakeJwt(inOneHour());
    setAccessToken(token);
    const api = backend(() => jsonResponse(200, {}));
    await createAuthFetch(api.fetch)("/api/v1/me");

    expect(api.requests).toHaveLength(1);
    expect(api.requests[0]!.headers.get("Authorization")).toBe(`Bearer ${token}`);
    expect(api.requests[0]!.headers.get("X-Session-Mode")).toBe("cookie");
  });

  it("refreshes an expired token before the request instead of waiting for a 401", async () => {
    setAccessToken(fakeJwt(anHourAgo()));
    const api = backend(() => jsonResponse(200, {}));
    await createAuthFetch(api.fetch)("/api/v1/todos");

    expect(paths(api.requests)).toEqual(["/api/v1/auth/refresh", "/api/v1/todos"]);
    expect(api.requests[1]!.headers.get("Authorization")).toBe(`Bearer ${api.refreshed}`);
    expect(accessToken()).toBe(api.refreshed);
  });

  it("on 401 refreshes once and retries with the body intact", async () => {
    setAccessToken(fakeJwt(inOneHour(), "revoked"));
    let first = true;
    const api = backend(async (request) => {
      if (first) {
        first = false;
        return jsonResponse(401, { error: "Invalid or missing access token." });
      }
      return jsonResponse(201, await request.json());
    });
    const response = await createAuthFetch(api.fetch)("/api/v1/todos", {
      method: "POST",
      body: JSON.stringify({ title: "Buy milk" }),
    });

    expect(response.status).toBe(201);
    expect(await response.json()).toEqual({ title: "Buy milk" });
    expect(paths(api.requests)).toEqual(["/api/v1/todos", "/api/v1/auth/refresh", "/api/v1/todos"]);
  });

  it("shares one refresh between concurrent requests", async () => {
    setAccessToken(fakeJwt(anHourAgo()));
    const api = backend(() => jsonResponse(200, {}));
    const authFetch = createAuthFetch(api.fetch);
    await Promise.all([authFetch("/api/v1/me"), authFetch("/api/v1/todos"), authFetch("/api/v1/me/tokens")]);

    expect(paths(api.requests).filter((p) => p === "/api/v1/auth/refresh")).toHaveLength(1);
  });

  it("signs out when the session can't be refreshed", async () => {
    setAccessToken(fakeJwt(inOneHour()));
    const fetchMock = vi.fn(async () => jsonResponse(401, { error: "Invalid refresh token." }));
    const response = await createAuthFetch(fetchMock as unknown as typeof fetch)("/api/v1/me");

    expect(response.status).toBe(401);
    expect(accessToken()).toBeNull();
  });

  it("never sends a token or refreshes for public endpoints", async () => {
    setAccessToken(fakeJwt(anHourAgo()));
    const api = backend(() => jsonResponse(200, {}));
    await createAuthFetch(api.fetch)("/api/v1/auth/login", { method: "POST", body: "{}" });
    await createAuthFetch(api.fetch)("/api/v1/plans");

    expect(paths(api.requests)).toEqual(["/api/v1/auth/login", "/api/v1/plans"]);
    expect(api.requests.every((r) => !r.headers.has("Authorization"))).toBe(true);
  });

  it("reuses a token another tab obtained instead of rotating the cookie again", async () => {
    setAccessToken(fakeJwt(anHourAgo()));
    // Simulate another tab finishing a refresh just before ours runs.
    const fromOtherTab = fakeJwt(inOneHour(), "other-tab");
    localStorage.setItem("taskly.access", fromOtherTab);
    const api = backend(() => jsonResponse(200, {}));

    const { refreshSession } = await import("~/auth/session");
    // Our in-memory view is still the stale token.
    expect(await refreshSession(api.fetch)).toBe(true);
    expect(paths(api.requests)).not.toContain("/api/v1/auth/refresh");
    expect(accessToken()).toBe(fromOtherTab);
  });
});
