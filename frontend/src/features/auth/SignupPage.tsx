import { A } from "@solidjs/router";
import { useMutation, useQueryClient } from "@tanstack/solid-query";
import { createSignal } from "solid-js";

import { signup, startSession } from "~/auth/actions";
import { Field, FormError } from "~/components/Field";
import { AuthCard } from "~/components/Layout";
import { errorMessage, fieldError, t } from "~/i18n";

const FIELDS = ["email", "password", "full_name"];

export default function SignupPage() {
  const queryClient = useQueryClient();
  const [fullName, setFullName] = createSignal("");
  const [email, setEmail] = createSignal("");
  const [password, setPassword] = createSignal("");

  const mutation = useMutation(() => ({
    mutationFn: () => signup(email().trim(), password(), fullName().trim()),
    onSuccess: (session) => startSession(session, queryClient),
  }));

  const formError = () => {
    const error = mutation.error;
    return error && !FIELDS.some((f) => fieldError(error, f)) ? errorMessage(error) : undefined;
  };

  return (
    <AuthCard title={t("auth.signup.title")}>
      <form
        novalidate
        onSubmit={(e) => {
          e.preventDefault();
          mutation.mutate();
        }}
      >
        <FormError message={formError()} />
        <Field
          label={`${t("auth.fullName")} (${t("common.optional")})`}
          name="name"
          autocomplete="name"
          maxLength={150}
          value={fullName()}
          onInput={(e) => setFullName(e.currentTarget.value)}
          error={fieldError(mutation.error, "full_name")}
        />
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
          autocomplete="new-password"
          required
          minLength={8}
          hint={t("auth.passwordHint")}
          value={password()}
          onInput={(e) => setPassword(e.currentTarget.value)}
          error={fieldError(mutation.error, "password")}
        />
        <button type="submit" class="btn btn-block" disabled={mutation.isPending}>
          {t("auth.signup.submit")}
        </button>
      </form>
      <p class="muted center">
        {t("auth.signup.hasAccount")} <A href="/login">{t("auth.signup.loginLink")}</A>
      </p>
    </AuthCard>
  );
}
