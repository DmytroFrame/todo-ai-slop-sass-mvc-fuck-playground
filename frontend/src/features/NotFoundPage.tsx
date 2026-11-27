import { A } from "@solidjs/router";

import { t } from "~/i18n";

export default function NotFoundPage() {
  return (
    <section class="empty-state">
      <h1>404</h1>
      <p class="muted">{t("errors.notFoundPage")}</p>
      <A href="/" class="btn">
        {t("errors.toHome")}
      </A>
    </section>
  );
}
