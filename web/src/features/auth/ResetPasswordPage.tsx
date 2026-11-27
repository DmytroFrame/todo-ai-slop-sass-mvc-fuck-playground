import { A, useSearchParams } from "@solidjs/router";
import { useMutation, useQueryClient } from "@tanstack/solid-query";
import { Match, Switch, createSignal } from "solid-js";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import { endLocalSession } from "~/auth/actions";
import { Field, FormError } from "~/components/Field";
import { AuthCard } from "~/components/Layout";
import { errorMessage, fieldError, t } from "~/i18n";

export default function ResetPasswordPage() {
  const queryClient = useQueryClient();
  const [params] = useSearchParams();
  const token = () => (typeof params.token === "string" ? params.token : "");
  const [password, setPassword] = createSignal("");

  const mutation = useMutation(() => ({
    mutationFn: async () =>
      unwrap(
        await api.POST("/api/v1/auth/password-reset/confirm", {
          body: { token: token(), new_password: password() },
        }),
      ),
    // The API ended every session of this account, including any in this browser.
    onSuccess: () => endLocalSession(queryClient),
  }));

  return (
    <AuthCard title={t("auth.reset.title")}>
      <Switch>
        <Match when={!token()}>
          <div class="alert alert-error">{t("auth.reset.missingToken")}</div>
          <p class="center">
            <A href="/forgot-password">{t("auth.forgot.title")}</A>
          </p>
        </Match>
        <Match when={mutation.isSuccess}>
          <div class="alert alert-success" role="status">
            {t("auth.reset.done")}
          </div>
          <A href="/login" class="btn btn-block">
            {t("auth.login.submit")}
          </A>
        </Match>
        <Match when={true}>
          <form
            novalidate
            onSubmit={(e) => {
              e.preventDefault();
              mutation.mutate();
            }}
          >
            <FormError
              message={
                mutation.error && !fieldError(mutation.error, "new_password")
                  ? errorMessage(mutation.error)
                  : undefined
              }
            />
            <Field
              label={t("auth.newPassword")}
              type="password"
              autocomplete="new-password"
              required
              minLength={8}
              autofocus
              hint={t("auth.passwordHint")}
              value={password()}
              onInput={(e) => setPassword(e.currentTarget.value)}
              error={fieldError(mutation.error, "new_password")}
            />
            <button type="submit" class="btn btn-block" disabled={mutation.isPending}>
              {t("auth.reset.submit")}
            </button>
          </form>
        </Match>
      </Switch>
    </AuthCard>
  );
}
