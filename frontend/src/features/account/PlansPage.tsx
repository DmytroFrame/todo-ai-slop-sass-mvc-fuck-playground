import { useMutation, useQueryClient } from "@tanstack/solid-query";
import { For, Show } from "solid-js";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import { toast } from "~/components/Toasts";
import { errorMessage, t, translateServerMessage } from "~/i18n";

import { type Plan, keys, useMe, usePlans } from "./queries";

export default function PlansPage() {
  const queryClient = useQueryClient();
  const me = useMe();
  const plans = usePlans();

  const change = useMutation(() => ({
    mutationFn: async (plan: Plan["code"]) => unwrap(await api.PUT("/api/v1/me/plan", { body: { plan } })),
    onSuccess: (updated) => {
      queryClient.setQueryData(keys.me, updated);
      toast(t("plans.switched", { plan: updated.subscription.name }));
    },
    onError: (error) => toast(errorMessage(error), "error"),
  }));

  return (
    <section>
      <h1>{t("plans.title")}</h1>
      <p class="muted">{t("plans.lead")}</p>
      <div class="plans">
        <For each={plans.data}>
          {(plan) => {
            const current = () => me.data?.plan === plan.code;
            return (
              <article class="card plan" classList={{ current: current() }}>
                <h2>{plan.name}</h2>
                <p class="price">
                  ${plan.price_monthly}
                  <span>{t("plans.perMonth")}</span>
                </p>
                <ul>
                  <For each={plan.features}>{(feature) => <li>{translateServerMessage(feature)}</li>}</For>
                </ul>
                <Show
                  when={!current()}
                  fallback={
                    <button type="button" class="btn btn-block" disabled>
                      {t("plans.current")}
                    </button>
                  }
                >
                  <button
                    type="button"
                    class="btn btn-block"
                    classList={{ "btn-secondary": plan.price_monthly === 0 }}
                    disabled={change.isPending || !me.data}
                    onClick={() => change.mutate(plan.code)}
                  >
                    {t("plans.choose", { plan: plan.name })}
                  </button>
                </Show>
              </article>
            );
          }}
        </For>
      </div>
    </section>
  );
}
