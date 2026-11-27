import { For, Show, createSignal } from "solid-js";

import { Dialog } from "~/components/Dialog";
import { Field, FormError } from "~/components/Field";
import { errorMessage, fieldError, t } from "~/i18n";

import { type Priority, type Todo, useUpdateTodo } from "./queries";

const PRIORITIES: Priority[] = ["low", "medium", "high"];
const FIELDS = ["title", "notes", "priority", "due_date", "is_done"];

/** Edit dialog for one task; sends only the fields that changed. */
export function TodoEditor(props: { todo: Todo; onClose: () => void }) {
  // Seeded once from the task being edited; the dialog is re-created per task.
  // eslint-disable-next-line solid/reactivity
  const initial = props.todo;
  const [title, setTitle] = createSignal(initial.title);
  const [notes, setNotes] = createSignal(initial.notes);
  const [priority, setPriority] = createSignal<Priority>(initial.priority);
  const [dueDate, setDueDate] = createSignal(initial.due_date ?? "");
  const [done, setDone] = createSignal(initial.is_done);
  const update = useUpdateTodo();

  const save = () => {
    const changes = {
      ...(title() !== initial.title ? { title: title() } : {}),
      ...(notes() !== initial.notes ? { notes: notes() } : {}),
      ...(priority() !== initial.priority ? { priority: priority() } : {}),
      ...(dueDate() !== (initial.due_date ?? "") ? { due_date: dueDate() || null } : {}),
      ...(done() !== initial.is_done ? { is_done: done() } : {}),
    };
    if (Object.keys(changes).length === 0) return props.onClose();
    update.mutate({ id: initial.id, changes }, { onSuccess: () => props.onClose() });
  };

  const formError = () =>
    update.error && !FIELDS.some((f) => fieldError(update.error, f)) ? errorMessage(update.error) : undefined;

  return (
    <Dialog open title={t("todos.edit")} onClose={() => props.onClose()}>
      <form
        novalidate
        onSubmit={(e) => {
          e.preventDefault();
          save();
        }}
      >
        <FormError message={formError()} />
        <Field
          label={t("todos.field.title")}
          required
          maxLength={200}
          value={title()}
          onInput={(e) => setTitle(e.currentTarget.value)}
          error={fieldError(update.error, "title")}
        />
        <div class="field" classList={{ "has-error": !!fieldError(update.error, "notes") }}>
          <label for="todo-notes">{t("todos.field.notes")}</label>
          <textarea
            id="todo-notes"
            rows={3}
            value={notes()}
            onInput={(e) => setNotes(e.currentTarget.value)}
          />
          <Show when={fieldError(update.error, "notes")}>
            <p class="error-text">{fieldError(update.error, "notes")}</p>
          </Show>
        </div>
        <div class="field-row">
          <div class="field">
            <label for="todo-priority">{t("todos.field.priority")}</label>
            <select
              id="todo-priority"
              value={priority()}
              onChange={(e) => setPriority(e.currentTarget.value as Priority)}
            >
              <For each={PRIORITIES}>{(p) => <option value={p}>{t(`priority.${p}`)}</option>}</For>
            </select>
          </div>
          <Field
            label={t("todos.field.dueDate")}
            type="date"
            value={dueDate()}
            onInput={(e) => setDueDate(e.currentTarget.value)}
            error={fieldError(update.error, "due_date")}
          />
        </div>
        <label class="checkbox">
          <input type="checkbox" checked={done()} onChange={(e) => setDone(e.currentTarget.checked)} />
          {t("todos.field.done")}
        </label>
        <div class="dialog-actions">
          <button type="button" class="btn btn-secondary" onClick={() => props.onClose()}>
            {t("common.cancel")}
          </button>
          <button type="submit" class="btn" disabled={update.isPending}>
            {update.isPending ? t("common.saving") : t("common.save")}
          </button>
        </div>
      </form>
    </Dialog>
  );
}
