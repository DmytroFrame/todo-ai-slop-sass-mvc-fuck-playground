import { useSearchParams } from "@solidjs/router";
import { keepPreviousData, useMutation, useQuery, useQueryClient } from "@tanstack/solid-query";
import { For, Show, createSignal, onCleanup } from "solid-js";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import { toast } from "~/components/Toasts";
import { errorMessage, formatDate, t, tp } from "~/i18n";

import { useMe } from "../account/queries";
import { refetchAfterMutation } from "~/api/refetch";

const PAGE = 50;
const adminKeys = { all: ["admin"] as const };

/** Admins see every user and every active session, and can end any session. */
export default function AdminPage() {
  const me = useMe();
  return (
    <Show when={me.data} fallback={<p class="muted">{t("app.loading")}</p>}>
      {(user) => (
        <Show when={user().is_admin} fallback={<p class="empty">{t("admin.forbidden")}</p>}>
          <AdminConsole />
        </Show>
      )}
    </Show>
  );
}

function AdminConsole() {
  const queryClient = useQueryClient();
  const [params, setParams] = useSearchParams();
  const userFilter = () =>
    typeof params.user === "string" && /^\d+$/.test(params.user) ? Number(params.user) : null;
  const [search, setSearch] = createSignal(typeof params.q === "string" ? params.q : "");
  let timer: ReturnType<typeof setTimeout> | undefined;
  onCleanup(() => clearTimeout(timer));

  const users = useQuery(() => ({
    queryKey: [...adminKeys.all, "users", params.q ?? ""],
    queryFn: async () =>
      unwrap(
        await api.GET("/api/v1/admin/users", {
          params: { query: { q: (params.q as string) || undefined, limit: PAGE } },
        }),
      ),
    placeholderData: keepPreviousData,
  }));
  const sessions = useQuery(() => ({
    queryKey: [...adminKeys.all, "sessions", userFilter()],
    queryFn: async () =>
      unwrap(
        await api.GET("/api/v1/admin/sessions", {
          params: { query: { user_id: userFilter() ?? undefined, limit: 100 } },
        }),
      ),
    placeholderData: keepPreviousData,
  }));
  const refresh = () => void refetchAfterMutation(queryClient, adminKeys.all);

  const endSession = useMutation(() => ({
    mutationFn: async (id: number) =>
      unwrap(await api.DELETE("/api/v1/admin/sessions/{id}", { params: { path: { id } } })),
    onSuccess: () => {
      toast(t("sessions.ended"));
      refresh();
    },
    onError: (error) => toast(errorMessage(error), "error"),
  }));
  const endUserSessions = useMutation(() => ({
    mutationFn: async (id: number) =>
      unwrap(await api.DELETE("/api/v1/admin/users/{id}/sessions", { params: { path: { id } } })),
    onSuccess: (result) => {
      toast(tp("admin.endedUserSessions", result.deleted));
      refresh();
    },
    onError: (error) => toast(errorMessage(error), "error"),
  }));

  return (
    <section class="admin">
      <h1>{t("admin.title")}</h1>

      <section class="card">
        <div class="page-head">
          <h2>{t("admin.users")}</h2>
          <Show when={users.data}>{(page) => <span class="muted">{page().count}</span>}</Show>
        </div>
        <input
          type="search"
          class="search"
          placeholder={t("admin.searchUsers")}
          aria-label={t("admin.searchUsers")}
          value={search()}
          onInput={(e) => {
            const value = e.currentTarget.value;
            setSearch(value);
            clearTimeout(timer);
            timer = setTimeout(() => setParams({ q: value || undefined }, { replace: true }), 250);
          }}
        />
        <div class="table-wrap">
          <table class="table" data-testid="admin-users">
            <thead>
              <tr>
                <th>{t("auth.email")}</th>
                <th>{t("admin.plan")}</th>
                <th>{t("admin.sessions")}</th>
                <th>{t("admin.lastLogin")}</th>
                <th />
              </tr>
            </thead>
            <tbody>
              <For each={users.data?.results}>
                {(u) => (
                  <tr classList={{ selected: userFilter() === u.id }}>
                    <td>
                      <button
                        type="button"
                        class="link-button"
                        onClick={() => setParams({ user: String(u.id) })}
                      >
                        {u.email}
                      </button>
                      <Show when={u.is_admin}>
                        {" "}
                        <span class="badge">admin</span>
                      </Show>
                      <Show when={!u.email_verified}>
                        {" "}
                        <span class="badge">{t("settings.unverified")}</span>
                      </Show>
                    </td>
                    <td>{u.plan}</td>
                    <td>{u.session_count}</td>
                    <td>
                      {u.last_login_at
                        ? formatDate(u.last_login_at, { dateStyle: "medium", timeStyle: "short" })
                        : "—"}
                    </td>
                    <td class="right">
                      <button
                        type="button"
                        class="btn btn-sm btn-secondary"
                        disabled={u.session_count === 0 || endUserSessions.isPending}
                        onClick={() => endUserSessions.mutate(u.id)}
                      >
                        {t("admin.endAll")}
                      </button>
                    </td>
                  </tr>
                )}
              </For>
            </tbody>
          </table>
        </div>
      </section>

      <section class="card">
        <div class="page-head">
          <h2>
            {userFilter() ? t("admin.sessionsOfUser") : t("admin.allSessions")}{" "}
            <Show when={sessions.data}>{(page) => <span class="muted">{page().count}</span>}</Show>
          </h2>
          <Show when={userFilter()}>
            <button type="button" class="link-button" onClick={() => setParams({ user: undefined })}>
              {t("admin.showAll")}
            </button>
          </Show>
        </div>
        <div class="table-wrap">
          <table class="table" data-testid="admin-sessions">
            <thead>
              <tr>
                <th>{t("auth.email")}</th>
                <th>{t("admin.device")}</th>
                <th>IP</th>
                <th>{t("admin.lastActive")}</th>
                <th />
              </tr>
            </thead>
            <tbody>
              <For each={sessions.data?.results}>
                {(s) => (
                  <tr>
                    <td>{s.user.email}</td>
                    <td class="ua" title={s.user_agent}>
                      {s.user_agent || "—"}
                    </td>
                    <td>{s.ip || "—"}</td>
                    <td>{formatDate(s.last_used_at, { dateStyle: "medium", timeStyle: "short" })}</td>
                    <td class="right">
                      <button
                        type="button"
                        class="btn btn-sm btn-danger"
                        disabled={endSession.isPending}
                        onClick={() => endSession.mutate(s.id)}
                      >
                        {t("sessions.end")}
                      </button>
                    </td>
                  </tr>
                )}
              </For>
            </tbody>
          </table>
        </div>
      </section>
    </section>
  );
}
