import { A } from "@solidjs/router";
import { useMutation } from "@tanstack/solid-query";
import { Show, createSignal } from "solid-js";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import { Field, FormError } from "~/components/Field";
import { AuthCard } from "~/components/Layout";
import { errorMessage, fieldError, t } from "~/i18n";

export default function ForgotPasswordPage() {
  const [email, setEmail] = createSignal("");
  const mutation = useMutation(() => ({
    mutationFn: async () =>
      unwrap(await api.POST("/api/v1/auth/password-reset", { body: { email: email().trim() } })),
  }));

  return (
    <AuthCard title={t("auth.forgot.title")}>
      <Show
        when={!mutation.isSuccess}
        fallback={
          <div class="alert alert-success" role="status">
            {t("auth.forgot.sent")}
          </div>
        }
      >
        <p class="muted">{t("auth.forgot.lead")}</p>
        <form
          novalidate
          onSubmit={(e) => {
            e.preventDefault();
            mutation.mutate();
          }}
        >
          <FormError
            message={
              mutation.error && !fieldError(mutation.error, "email")
                ? errorMessage(mutation.error)
                : undefined
            }
          />
          <Field
            label={t("auth.email")}
            type="email"
            autocomplete="email"
            required
            autofocus
            value={email()}
            onInput={(e) => setEmail(e.currentTarget.value)}
            error={fieldError(mutation.error, "email")}
          />
          <button type="submit" class="btn btn-block" disabled={mutation.isPending}>
            {t("auth.forgot.submit")}
          </button>
        </form>
      </Show>
      <p class="muted center">
        <A href="/login">{t("auth.forgot.back")}</A>
      </p>
    </AuthCard>
  );
}
