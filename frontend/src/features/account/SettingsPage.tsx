import { useNavigate } from "@solidjs/router";
import { useMutation, useQuery, useQueryClient } from "@tanstack/solid-query";
import { For, Show, createSignal } from "solid-js";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import { endLocalSession, startSession } from "~/auth/actions";
import { SESSION_HEADERS } from "~/auth/session";
import { Field, FormError } from "~/components/Field";
import { toast } from "~/components/Toasts";
import { errorMessage, fieldError, formatDate, t } from "~/i18n";

import { type Me, keys, useMe } from "./queries";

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
  const change = useMutation(() => ({
    mutationFn: async () =>
      unwrap(
        await api.POST("/api/v1/me/password", {
          body: { current_password: current(), new_password: next() },
          headers: SESSION_HEADERS,
        }),
      ),
    onSuccess: (session) => {
      // Every other session was revoked; this one continues with the fresh tokens.
      startSession(session, queryClient);
      setCurrent("");
      setNext("");
      toast(t("settings.passwordChanged"));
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
        <button type="submit" class="btn" disabled={change.isPending}>
          {t("common.save")}
        </button>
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
    void queryClient.invalidateQueries({ queryKey: keys.tokens });
    void queryClient.invalidateQueries({ queryKey: keys.me });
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

function SessionsSection() {
  const queryClient = useQueryClient();
  const navigate = useNavigate();
  const logoutAll = useMutation(() => ({
    mutationFn: async () => unwrap(await api.POST("/api/v1/auth/logout-all", { headers: SESSION_HEADERS })),
    onSuccess: () => {
      endLocalSession(queryClient);
      navigate("/login", { replace: true });
    },
    onError: (error) => toast(errorMessage(error), "error"),
  }));

  return (
    <section class="card">
      <h2>{t("settings.sessions")}</h2>
      <p class="muted">{t("settings.sessionsLead")}</p>
      <button
        type="button"
        class="btn btn-secondary"
        disabled={logoutAll.isPending}
        onClick={() => logoutAll.mutate()}
      >
        {t("settings.logoutAll")}
      </button>
    </section>
  );
}

function DangerSection() {
  const queryClient = useQueryClient();
  const navigate = useNavigate();
  const [password, setPassword] = createSignal("");
  const remove = useMutation(() => ({
    mutationFn: async () =>
      unwrap(await api.DELETE("/api/v1/me", { body: { password: password() }, headers: SESSION_HEADERS })),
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
