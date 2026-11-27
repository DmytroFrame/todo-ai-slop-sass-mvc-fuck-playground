import { A, type RouteSectionProps, useLocation, useNavigate, useSearchParams } from "@solidjs/router";
import { useQueryClient } from "@tanstack/solid-query";
import { For, type JSX, Show, createEffect } from "solid-js";

import { logout } from "~/auth/actions";
import { accessToken } from "~/auth/session";
import { useMe } from "~/features/account/queries";
import { LOCALES, type Locale, locale, setLocale, t } from "~/i18n";

import { Toasts } from "./Toasts";

function LanguageSelect() {
  return (
    <label class="lang-select">
      <span class="visually-hidden">{t("nav.language")}</span>
      <select value={locale()} onChange={(e) => setLocale(e.currentTarget.value as Locale)}>
        <For each={LOCALES}>{(l) => <option value={l.code}>{l.label}</option>}</For>
      </select>
    </label>
  );
}

/** App shell: header, main content, toasts. */
export function Layout(props: RouteSectionProps) {
  const queryClient = useQueryClient();
  const navigate = useNavigate();
  const me = useMe();

  const onLogout = async () => {
    await logout(queryClient);
    navigate("/login", { replace: true });
  };

  return (
    <>
      <a class="skip-link" href="#main">
        {t("app.skipToContent")}
      </a>
      <header class="topbar">
        <div class="container topbar-inner">
          <A href="/" class="brand" end>
            <span class="brand-mark" aria-hidden="true">
              ✓
            </span>
            {t("app.name")}
          </A>
          <nav class="nav" aria-label="Main">
            <Show when={accessToken()}>
              <A href="/" end>
                {t("nav.tasks")}
              </A>
              <A href="/plans">{t("nav.plans")}</A>
              <A href="/settings">{t("nav.settings")}</A>
              <Show when={me.data?.is_admin}>
                <A href="/admin">{t("nav.admin")}</A>
              </Show>
            </Show>
            <LanguageSelect />
            <Show when={accessToken()}>
              <button type="button" class="link-button" onClick={onLogout}>
                {t("nav.logout")}
              </button>
            </Show>
          </nav>
        </div>
      </header>
      <main id="main" class="container main">
        {props.children}
      </main>
      <Toasts />
    </>
  );
}

/** Only same-site paths are allowed as redirect targets (no open redirects). */
export function safeNext(value: unknown): string {
  return typeof value === "string" && value.startsWith("/") && !value.startsWith("//") ? value : "/";
}

/** Redirect to /login (remembering where to come back) when signed out. */
export function RequireAuth(props: { children: JSX.Element }) {
  const location = useLocation();
  const navigate = useNavigate();
  createEffect(() => {
    if (!accessToken()) {
      const next = location.pathname === "/" && !location.search ? "" : location.pathname + location.search;
      navigate(next ? `/login?next=${encodeURIComponent(next)}` : "/login", { replace: true });
    }
  });
  return <Show when={accessToken()}>{props.children}</Show>;
}

/** Login/signup pages: once signed in, continue to ?next= or the task list. */
export function GuestOnly(props: { children: JSX.Element }) {
  const navigate = useNavigate();
  const [params] = useSearchParams();
  createEffect(() => {
    if (accessToken()) navigate(safeNext(params.next), { replace: true });
  });
  return <Show when={!accessToken()}>{props.children}</Show>;
}

/** Centered card used by auth pages. */
export function AuthCard(props: { title: string; children: JSX.Element }) {
  return (
    <section class="auth-card card">
      <h1>{props.title}</h1>
      {props.children}
    </section>
  );
}
