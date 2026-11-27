import { type JSX, createEffect, onCleanup } from "solid-js";

import { t } from "~/i18n";

/**
 * Native <dialog> as a modal: focus trapping, Escape and the backdrop come
 * from the browser, no library needed.
 */
export function Dialog(props: { open: boolean; title: string; onClose: () => void; children: JSX.Element }) {
  let ref!: HTMLDialogElement;

  createEffect(() => {
    if (props.open && !ref.open) ref.showModal();
    else if (!props.open && ref.open) ref.close();
  });
  onCleanup(() => ref?.open && ref.close());

  return (
    <dialog
      ref={ref}
      class="dialog"
      aria-labelledby="dialog-title"
      onClose={() => props.onClose()}
      onClick={(event) => event.target === ref && props.onClose()}
    >
      <div class="dialog-body">
        <header class="dialog-header">
          <h2 id="dialog-title">{props.title}</h2>
          <button
            type="button"
            class="icon-button"
            aria-label={t("common.close")}
            onClick={() => props.onClose()}
          >
            ×
          </button>
        </header>
        {props.children}
      </div>
    </dialog>
  );
}
