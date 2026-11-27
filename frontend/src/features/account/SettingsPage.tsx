import { useNavigate } from "@solidjs/router";
import { useMutation, useQuery, useQueryClient } from "@tanstack/solid-query";
import { For, Show, createSignal } from "solid-js";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import { endLocalSession } from "~/auth/actions";
import { Field, FormError } from "~/components/Field";
import { toast } from "~/components/Toasts";
import { errorMessage, fieldError, formatDate, t, tp } from "~/i18n";

import { type Me, keys, useMe } from "./queries";
import { refetchAfterMutation } from "~/api/refetch";

const onlyFormError = (error: unknown, fields: string[]) =>
  error && !fields.some((f) => fieldError(error, f)) ? errorMessage(error) : undefined;

function ProfileSection(props: { me: Me }) {
  const queryClient = useQueryClient();
  // eslint-disable-next-line solid/reactivity -- initial value only
  const [name, setName] = createSignal(props.me.full_name);
  const save = useMutation(() => ({
    mutationFn: async () => unwrap(await api.PATCH("/api/v1/me", { body: { full_name: name().trim() } })),
    onSuccess: (me) => {
      queryClient.setQueryData(keys.me, me);
      toast(t("settings.profileSaved"));
    },
  }));

  return (
    <section class="card">
      <h2>{t("settings.profile")}</h2>
      <p class="muted">
        {props.me.email}{" "}
        <span class="badge" classList={{ "badge-ok": props.me.email_verified }}>
          {props.me.email_verified ? t("settings.verified") : t("settings.unverified")}
        </span>
      </p>
      <form
        novalidate
        onSubmit={(e) => {
          e.preventDefault();
          save.mutate();
        }}
      >
        <FormError message={onlyFormError(save.error, ["full_name"])} />
        <Field
          label={t("auth.fullName")}
          autocomplete="name"
          maxLength={150}
          value={name()}
          onInput={(e) => setName(e.currentTarget.value)}
          error={fieldError(save.error, "full_name")}
        />
        <button type="submit" class="btn" disabled={save.isPending}>
          {t("common.save")}
        </button>
      </form>
    </section>
  );
}

function PasswordSection() {
  const queryClient = useQueryClient();
  const [current, setCurrent] = createSignal("");
  const [next, setNext] = createSignal("");
  const [signOutOthers, setSignOutOthers] = createSignal(false);
  const change = useMutation(() => ({
    mutationFn: async () =>
      unwrap(
        await api.POST("/api/v1/me/password", {
          body: {
            current_password: current(),
            new_password: next(),
            sign_out_other_sessions: signOutOthers(),
          },
        }),
      ),
    onSuccess: (result) => {
      // This session stays signed in; others only if the box was ticked.
      setCurrent("");
      setNext("");
      void refetchAfterMutation(queryClient, keys.sessions);
      toast(
        result.signed_out_sessions > 0
          ? tp("settings.passwordChangedSignedOut", result.signed_out_sessions)
          : t("settings.passwordChanged"),
      );
    },
  }));

  return (
    <section class="card">
      <h2>{t("settings.password")}</h2>
      <form
        novalidate
        onSubmit={(e) => {
          e.preventDefault();
          change.mutate();
        }}
      >
        <FormError message={onlyFormError(change.error, ["current_password", "new_password"])} />
        <Field
          label={t("auth.currentPassword")}
          type="password"
          autocomplete="current-password"
          value={current()}
          onInput={(e) => setCurrent(e.currentTarget.value)}
          error={fieldError(change.error, "current_password")}
        />
        <Field
          label={t("auth.newPassword")}
          type="password"
          autocomplete="new-password"
          hint={t("auth.passwordHint")}
          value={next()}
          onInput={(e) => setNext(e.currentTarget.value)}
          error={fieldError(change.error, "new_password")}
        />
        <label class="checkbox">
          <input
            type="checkbox"
            checked={signOutOthers()}
            onChange={(e) => setSignOutOthers(e.currentTarget.checked)}
          />
          {t("settings.signOutOthersToo")}
        </label>
        <div>
          <button type="submit" class="btn" disabled={change.isPending}>
            {t("common.save")}
          </button>
        </div>
      </form>
    </section>
  );
}

function TokensSection() {
  const queryClient = useQueryClient();
  const [name, setName] = createSignal("");
  const [newKey, setNewKey] = createSignal<string | null>(null);
  const [copied, setCopied] = createSignal(false);

  const tokens = useQuery(() => ({
    queryKey: keys.tokens,
    queryFn: async () => unwrap(await api.GET("/api/v1/me/tokens")).results,
  }));
  const refresh = () => {
    void refetchAfterMutation(queryClient, keys.tokens);
    void refetchAfterMutation(queryClient, keys.me);
  };
  const create = useMutation(() => ({
    mutationFn: async () => unwrap(await api.POST("/api/v1/me/tokens", { body: { name: name().trim() } })),
    onSuccess: (created) => {
      setNewKey(created.key);
      setCopied(false);
      setName("");
      refresh();
    },
  }));
  const revoke = useMutation(() => ({
    mutationFn: async (id: number) =>
      unwrap(await api.DELETE("/api/v1/me/tokens/{id}", { params: { path: { id } } })),
    onSuccess: () => {
      toast(t("settings.revoked"));
      refresh();
    },
    onError: (error) => toast(errorMessage(error), "error"),
  }));

  const copy = async (key: string) => {
    try {
      await navigator.clipboard.writeText(key);
      setCopied(true);
    } catch {
      // Clipboard blocked: the key stays selectable on screen.
    }
  };

  return (
    <section class="card">
      <h2>{t("settings.tokens")}</h2>
      <p class="muted">{t("settings.tokensLead")}</p>

      <Show when={newKey()}>
        {(key) => (
          <div class="alert alert-success new-token" role="status">
            <p>{t("settings.tokenCreated")}</p>
            <div class="token-row">
              <code class="token" data-testid="new-token">
                {key()}
              </code>
              <button type="button" class="btn btn-sm" onClick={() => void copy(key())}>
                {copied() ? t("common.copied") : t("common.copy")}
              </button>
            </div>
          </div>
        )}
      </Show>

      <Show when={tokens.data?.length} fallback={<p class="muted">{t("settings.noTokens")}</p>}>
        <ul class="token-list">
          <For each={tokens.data}>
            {(token) => (
              <li>
                <div>
                  <strong>{token.name}</strong> <code>{token.prefix}…</code>
                  <div class="muted small">
                    {token.last_used_at
                      ? t("settings.tokenLastUsed", {
                          date: formatDate(token.last_used_at, { dateStyle: "medium", timeStyle: "short" }),
                        })
                      : t("settings.tokenNeverUsed")}
                  </div>
                </div>
                <button
                  type="button"
                  class="btn btn-sm btn-danger"
                  disabled={revoke.isPending}
                  onClick={() => revoke.mutate(token.id)}
                >
                  {t("settings.revoke")}
                </button>
              </li>
            )}
          </For>
        </ul>
      </Show>

      <form
        class="inline-form"
        novalidate
        onSubmit={(e) => {
          e.preventDefault();
          create.mutate();
        }}
      >
        <FormError message={onlyFormError(create.error, ["name"])} />
        <Field
          label={t("settings.tokenName")}
          placeholder={t("settings.tokenNamePlaceholder")}
          maxLength={100}
          value={name()}
          onInput={(e) => setName(e.currentTarget.value)}
          error={fieldError(create.error, "name")}
        />
        <button type="submit" class="btn" disabled={create.isPending}>
          {t("settings.createToken")}
        </button>
      </form>
    </section>
  );
}

/** "Chrome on macOS"-style label from a User-Agent; good enough for a device list. */
function describeAgent(ua: string): string {
  if (!ua) return t("sessions.unknownDevice");
  const browser =
    [
      ["Edg/", "Edge"],
      ["OPR/", "Opera"],
      ["Firefox/", "Firefox"],
      ["Chrome/", "Chrome"],
      ["Safari/", "Safari"],
    ].find(([needle]) => ua.includes(needle!))?.[1] ?? ua.split(/[/ ]/)[0];
  const os = [
    ["iPhone", "iOS"],
    ["iPad", "iPadOS"],
    ["Android", "Android"],
    ["Mac OS X", "macOS"],
    ["Windows", "Windows"],
    ["Linux", "Linux"],
  ].find(([needle]) => ua.includes(needle!))?.[1];
  return os ? `${browser} · ${os}` : (browser ?? ua);
}

function SessionsSection() {
  const queryClient = useQueryClient();
  const navigate = useNavigate();
  const sessions = useQuery(() => ({
    queryKey: keys.sessions,
    queryFn: async () => unwrap(await api.GET("/api/v1/sessions")).results,
  }));
  const refresh = () => void refetchAfterMutation(queryClient, keys.sessions);

  const endOne = useMutation(() => ({
    mutationFn: async (id: number) =>
      unwrap(await api.DELETE("/api/v1/sessions/{id}", { params: { path: { id } } })),
    onSuccess: () => {
      toast(t("sessions.ended"));
      refresh();
    },
    onError: (error) => toast(errorMessage(error), "error"),
  }));
  const endOthers = useMutation(() => ({
    mutationFn: async () =>
      unwrap(await api.DELETE("/api/v1/sessions", { params: { query: { keep_current: true } } })),
    onSuccess: (result) => {
      toast(tp("sessions.endedOthers", result.deleted));
      refresh();
    },
    onError: (error) => toast(errorMessage(error), "error"),
  }));
  const endAll = useMutation(() => ({
    mutationFn: async () => unwrap(await api.DELETE("/api/v1/sessions")),
    onSuccess: () => {
      endLocalSession(queryClient);
      navigate("/login", { replace: true });
    },
    onError: (error) => toast(errorMessage(error), "error"),
  }));

  return (
    <section class="card">
      <h2>{t("settings.sessions")}</h2>
      <p class="muted">{t("sessions.lead")}</p>
      <ul class="session-list" data-testid="sessions">
        <For each={sessions.data}>
          {(s) => (
            <li classList={{ current: s.current }}>
              <div>
                <strong>{describeAgent(s.user_agent)}</strong>
                <Show when={s.current}>
                  {" "}
                  <span class="badge badge-ok">{t("sessions.thisDevice")}</span>
                </Show>
                <div class="muted small">
                  {s.ip || "—"} ·{" "}
                  {t("sessions.lastActive", {
                    date: formatDate(s.last_used_at, { dateStyle: "medium", timeStyle: "short" }),
                  })}
                </div>
                <div class="muted small">
                  {t("sessions.signedIn", { date: formatDate(s.created_at) })} ·{" "}
                  {t("sessions.expires", { date: formatDate(s.expires_at) })}
                </div>
              </div>
              <Show when={!s.current}>
                <button
                  type="button"
                  class="btn btn-sm btn-secondary"
                  disabled={endOne.isPending}
                  onClick={() => endOne.mutate(s.id)}
                >
                  {t("sessions.end")}
                </button>
              </Show>
            </li>
          )}
        </For>
      </ul>
      <div class="button-row">
        <button
          type="button"
          class="btn btn-secondary"
          disabled={endOthers.isPending || (sessions.data?.length ?? 0) < 2}
          onClick={() => endOthers.mutate()}
        >
          {t("sessions.endOthers")}
        </button>
        <button
          type="button"
          class="btn btn-secondary"
          disabled={endAll.isPending}
          onClick={() => endAll.mutate()}
        >
          {t("settings.logoutAll")}
        </button>
      </div>
    </section>
  );
}

function DangerSection() {
  const queryClient = useQueryClient();
  const navigate = useNavigate();
  const [password, setPassword] = createSignal("");
  const remove = useMutation(() => ({
    mutationFn: async () => unwrap(await api.DELETE("/api/v1/me", { body: { password: password() } })),
    onSuccess: () => {
      endLocalSession(queryClient);
      toast(t("settings.deleted"));
      navigate("/signup", { replace: true });
    },
  }));

  return (
    <section class="card danger-zone">
      <h2>{t("settings.danger")}</h2>
      <p class="muted">{t("settings.dangerLead")}</p>
      <form
        class="inline-form"
        novalidate
        onSubmit={(e) => {
          e.preventDefault();
          remove.mutate();
        }}
      >
        <FormError message={onlyFormError(remove.error, ["password"])} />
        <Field
          label={t("auth.password")}
          type="password"
          autocomplete="current-password"
          value={password()}
          onInput={(e) => setPassword(e.currentTarget.value)}
          error={fieldError(remove.error, "password")}
        />
        <button type="submit" class="btn btn-danger" disabled={remove.isPending || !password()}>
          {t("settings.deleteAccount")}
        </button>
      </form>
    </section>
  );
}

export default function SettingsPage() {
  const me = useMe();
  return (
    <section class="settings">
      <h1>{t("settings.title")}</h1>
      <Show when={me.data} keyed fallback={<p class="muted">{t("app.loading")}</p>}>
        {(user) => <ProfileSection me={user} />}
      </Show>
      <PasswordSection />
      <TokensSection />
      <SessionsSection />
      <DangerSection />
    </section>
  );
}
