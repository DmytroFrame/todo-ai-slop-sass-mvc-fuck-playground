import { A } from "@solidjs/router";
import { useMutation, useQueryClient } from "@tanstack/solid-query";
import { createSignal } from "solid-js";

import { login, startSession } from "~/auth/actions";
import { Field, FormError } from "~/components/Field";
import { AuthCard } from "~/components/Layout";
import { errorMessage, fieldError, t } from "~/i18n";

export default function LoginPage() {
  const queryClient = useQueryClient();
  const [email, setEmail] = createSignal("");
  const [password, setPassword] = createSignal("");

  // On success GuestOnly sends the user on to ?next= or the task list.
  const mutation = useMutation(() => ({
    mutationFn: () => login(email(), password()),
    onSuccess: (session) => startSession(session, queryClient),
  }));

  const formError = () => {
    const error = mutation.error;
    return error && !fieldError(error, "email") && !fieldError(error, "password")
      ? errorMessage(error)
      : undefined;
  };

  return (
    <AuthCard title={t("auth.login.title")}>
      <form
        novalidate
        onSubmit={(e) => {
          e.preventDefault();
          mutation.mutate();
        }}
      >
        <FormError message={formError()} />
        <Field
          label={t("auth.email")}
          type="email"
          name="email"
          autocomplete="email"
          required
          autofocus
          value={email()}
          onInput={(e) => setEmail(e.currentTarget.value)}
          error={fieldError(mutation.error, "email")}
        />
        <Field
          label={t("auth.password")}
          type="password"
          name="password"
          autocomplete="current-password"
          required
          value={password()}
          onInput={(e) => setPassword(e.currentTarget.value)}
          error={fieldError(mutation.error, "password")}
        />
        <button type="submit" class="btn btn-block" disabled={mutation.isPending}>
          {t("auth.login.submit")}
        </button>
      </form>
      <p class="muted center">
        <A href="/forgot-password">{t("auth.login.forgot")}</A>
      </p>
      <p class="muted center">
        {t("auth.login.noAccount")} <A href="/signup">{t("auth.login.signupLink")}</A>
      </p>
    </AuthCard>
  );
}
