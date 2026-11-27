import { A, useSearchParams } from "@solidjs/router";
import { useMutation, useQueryClient } from "@tanstack/solid-query";
import { Match, Switch, onMount } from "solid-js";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import { accessToken } from "~/auth/session";
import { AuthCard } from "~/components/Layout";
import { errorMessage, t } from "~/i18n";

import { keys } from "../account/queries";
import { refetchAfterMutation } from "~/api/refetch";

export default function VerifyEmailPage() {
  const queryClient = useQueryClient();
  const [params] = useSearchParams();
  const token = typeof params.token === "string" ? params.token : "";

  // The token is single-use, so confirm exactly once per page load.
  const mutation = useMutation(() => ({
    mutationFn: async () => unwrap(await api.POST("/api/v1/auth/verify-email", { body: { token } })),
    onSuccess: () => refetchAfterMutation(queryClient, keys.me),
  }));
  onMount(() => token && mutation.mutate());

  return (
    <AuthCard title={t("auth.verify.title")}>
      <Switch>
        <Match when={!token}>
          <div class="alert alert-error">{t("errors.invalidLink")}</div>
        </Match>
        <Match when={mutation.isSuccess}>
          <div class="alert alert-success" role="status">
            {t("auth.verify.done")}
          </div>
          <A href={accessToken() ? "/" : "/login"} class="btn btn-block">
            {accessToken() ? t("auth.verify.toApp") : t("auth.login.submit")}
          </A>
        </Match>
        <Match when={mutation.isError}>
          <div class="alert alert-error" role="alert">
            {errorMessage(mutation.error)}
          </div>
        </Match>
        <Match when={true}>
          <p class="muted center" role="status">
            {t("auth.verify.working")}
          </p>
        </Match>
      </Switch>
    </AuthCard>
  );
}
