import { For, createSignal } from "solid-js";

import { t } from "~/i18n";

type Toast = { id: number; message: string; kind: "success" | "error" };

const [toasts, setToasts] = createSignal<Toast[]>([]);
let nextId = 1;

export function toast(message: string, kind: Toast["kind"] = "success"): void {
  const id = nextId++;
  setToasts((list) => [...list.slice(-3), { id, message, kind }]);
  setTimeout(() => dismiss(id), kind === "error" ? 6000 : 3500);
}

function dismiss(id: number): void {
  setToasts((list) => list.filter((item) => item.id !== id));
}

/** Toast region; announced politely to screen readers. */
export function Toasts() {
  return (
    <div class="toasts" role="status" aria-live="polite">
      <For each={toasts()}>
        {(item) => (
          <div class={`toast toast-${item.kind}`}>
            <span>{item.message}</span>
            <button
              type="button"
              class="icon-button"
              aria-label={t("common.close")}
              onClick={() => dismiss(item.id)}
            >
              ×
            </button>
          </div>
        )}
      </For>
    </div>
  );
}
