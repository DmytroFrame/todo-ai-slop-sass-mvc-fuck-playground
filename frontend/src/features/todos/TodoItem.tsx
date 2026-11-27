import { Show } from "solid-js";

import { formatDate, t } from "~/i18n";

import type { Todo } from "./queries";

function isOverdue(todo: Todo): boolean {
  if (todo.is_done || !todo.due_date) return false;
  const today = new Date().toISOString().slice(0, 10); // the API compares in UTC
  return todo.due_date < today;
}

export function TodoItem(props: {
  todo: Todo;
  onToggle: () => void;
  onEdit: () => void;
  onDelete: () => void;
}) {
  const pending = () => props.todo.id < 0; // optimistic, not saved yet

  return (
    <li
      class="todo"
      classList={{ done: props.todo.is_done, overdue: isOverdue(props.todo), pending: pending() }}
      data-testid="todo"
    >
      <button
        type="button"
        class="check"
        role="checkbox"
        aria-checked={props.todo.is_done}
        aria-label={t(props.todo.is_done ? "todos.untoggle" : "todos.toggle", { title: props.todo.title })}
        disabled={pending()}
        onClick={() => props.onToggle()}
      >
        <Show when={props.todo.is_done}>✓</Show>
      </button>
      <div class="todo-body">
        <button
          type="button"
          class="todo-title"
          aria-label={`${t("todos.edit")}: ${props.todo.title}`}
          disabled={pending()}
          onClick={() => props.onEdit()}
        >
          {props.todo.title}
        </button>
        <div class="todo-meta">
          <span class={`badge prio-${props.todo.priority}`}>{t(`priority.${props.todo.priority}`)}</span>
          <Show when={props.todo.due_date}>
            {(due) => (
              <span class="due">
                {isOverdue(props.todo) ? `${t("todos.overdue")} · ` : ""}
                {t("todos.due", { date: formatDate(due(), { day: "numeric", month: "short" }) })}
              </span>
            )}
          </Show>
          <Show when={props.todo.notes}>
            <span class="notes">{props.todo.notes}</span>
          </Show>
        </div>
      </div>
      <button
        type="button"
        class="icon-button danger"
        aria-label={t("todos.deleteTask", { title: props.todo.title })}
        disabled={pending()}
        onClick={() => props.onDelete()}
      >
        ×
      </button>
    </li>
  );
}
