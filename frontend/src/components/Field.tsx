import { type JSX, Show, createUniqueId, splitProps } from "solid-js";

type FieldProps = JSX.InputHTMLAttributes<HTMLInputElement> & {
  label: string;
  error?: string | undefined;
  hint?: string | undefined;
};

/** Labelled input with hint and error text wired up for screen readers. */
export function Field(props: FieldProps) {
  const [local, input] = splitProps(props, ["label", "error", "hint", "id"]);
  // eslint-disable-next-line solid/reactivity -- an element id is fixed for the field's lifetime
  const id = local.id ?? createUniqueId();
  const describedBy = () =>
    [local.hint ? `${id}-hint` : "", local.error ? `${id}-error` : ""].filter(Boolean).join(" ") || undefined;

  return (
    <div class="field" classList={{ "has-error": !!local.error }}>
      <label for={id}>{local.label}</label>
      <input
        id={id}
        aria-invalid={local.error ? true : undefined}
        aria-describedby={describedBy()}
        {...input}
      />
      <Show when={local.hint && !local.error}>
        <p id={`${id}-hint`} class="hint">
          {local.hint}
        </p>
      </Show>
      <Show when={local.error}>
        <p id={`${id}-error`} class="error-text">
          {local.error}
        </p>
      </Show>
    </div>
  );
}

/** Banner for form-level errors. */
export function FormError(props: { message: string | undefined }) {
  return (
    <Show when={props.message}>
      <div class="alert alert-error" role="alert">
        {props.message}
      </div>
    </Show>
  );
}
