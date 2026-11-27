import { A, useSearchParams } from "@solidjs/router";
import { useMutation } from "@tanstack/solid-query";
import { For, Match, Show, Switch, createMemo, createSignal, onCleanup } from "solid-js";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import { toast } from "~/components/Toasts";
import { errorMessage, t, tp } from "~/i18n";

import { type Me, useMe } from "../account/queries";
import { TodoEditor } from "./TodoEditor";
import { TodoItem } from "./TodoItem";
import {
  type ListParams,
  PAGE_SIZE,
  STATUSES,
  type Todo,
  type TodoStatus,
  useClearCompleted,
  useCreateTodo,
  useDeleteTodo,
  useTodos,
  useUpdateTodo,
} from "./queries";

function VerifyNotice(props: { email: string }) {
  const resend = useMutation(() => ({
    mutationFn: async () => unwrap(await api.POST("/api/v1/auth/resend-verification")),
    onSuccess: () => toast(t("auth.verify.resent")),
    onError: (error) => toast(errorMessage(error), "error"),
  }));
  return (
    <div class="alert alert-warning verify-notice" role="status">
      <span>{t("auth.verify.notice", { email: props.email })}</span>
      <button
        type="button"
        class="btn btn-sm btn-secondary"
        disabled={resend.isPending}
        onClick={() => resend.mutate()}
      >
        {t("auth.verify.resend")}
      </button>
    </div>
  );
}

function Usage(props: { me: Me }) {
  const max = () => props.me.subscription.max_todos;
  return (
    <Show when={max()}>
      {(limit) => (
        <p class="usage">
          <meter min={0} max={limit()} value={props.me.usage.todos} />
          <span>
            {t("todos.usage", { used: props.me.usage.todos, max: limit(), plan: props.me.subscription.name })}
          </span>
          <Show when={props.me.usage.todos >= limit()}>
            <A href="/plans">{t("todos.upgrade")}</A>
          </Show>
        </p>
      )}
    </Show>
  );
}

export default function TodosPage() {
  const me = useMe();
  const [params, setParams] = useSearchParams();

  const list = createMemo<ListParams>(() => {
    const status = STATUSES.includes(params.status as TodoStatus) ? (params.status as TodoStatus) : "active";
    const page = Math.max(1, Number.parseInt(String(params.page ?? "1"), 10) || 1);
    return { status, q: typeof params.q === "string" ? params.q : "", page };
  });
  const verified = () => me.data?.email_verified === true;
  const todos = useTodos(list, verified);
  const pages = () => Math.max(1, Math.ceil((todos.data?.count ?? 0) / PAGE_SIZE));

  const create = useCreateTodo(list);
  const update = useUpdateTodo();
  const remove = useDeleteTodo();
  const clear = useClearCompleted();
  const [editing, setEditing] = createSignal<Todo | null>(null);

  // Search box updates the URL after a short pause, so history isn't spammed per keystroke.
  const [search, setSearch] = createSignal(list().q);
  let searchTimer: ReturnType<typeof setTimeout> | undefined;
  const onSearch = (value: string) => {
    setSearch(value);
    clearTimeout(searchTimer);
    searchTimer = setTimeout(
      () => setParams({ q: value || undefined, page: undefined }, { replace: true }),
      250,
    );
  };
  onCleanup(() => clearTimeout(searchTimer));

  const [title, setTitle] = createSignal("");
  const addTodo = (e: SubmitEvent) => {
    e.preventDefault();
    const value = title().trim();
    if (!value) return;
    setTitle("");
    create.mutate(
      { title: value },
      {
        onError: (error) => {
          setTitle(value); // give the text back so nothing is lost
          toast(errorMessage(error), "error");
        },
      },
    );
  };

  const onError = (error: unknown) => toast(errorMessage(error), "error");

  return (
    <section class="todos-page">
      <div class="page-head">
        <h1>{t("todos.title")}</h1>
        <Show when={todos.data}>
          {(data) => <span class="muted">{tp("todos.count", data().count)}</span>}
        </Show>
      </div>

      <Show when={me.data}>
        {(user) => (
          <>
            <Show when={!user().email_verified}>
              <VerifyNotice email={user().email} />
            </Show>
            <Usage me={user()} />
          </>
        )}
      </Show>

      <Show when={verified()}>
        <form class="quick-add" onSubmit={addTodo}>
          <label for="new-todo" class="visually-hidden">
            {t("todos.addPlaceholder")}
          </label>
          <input
            id="new-todo"
            placeholder={t("todos.addPlaceholder")}
            maxLength={200}
            autocomplete="off"
            autofocus
            value={title()}
            onInput={(e) => setTitle(e.currentTarget.value)}
          />
          <button type="submit" class="btn">
            {t("todos.add")}
          </button>
        </form>

        <div class="toolbar">
          <nav class="tabs" aria-label={t("todos.title")}>
            <For each={STATUSES}>
              {(status) => (
                <button
                  type="button"
                  class="tab"
                  aria-pressed={list().status === status}
                  onClick={() =>
                    setParams({ status: status === "active" ? undefined : status, page: undefined })
                  }
                >
                  {t(`todos.filter.${status}`)}
                </button>
              )}
            </For>
          </nav>
          <input
            type="search"
            class="search"
            placeholder={t("todos.search")}
            aria-label={t("todos.search")}
            value={search()}
            onInput={(e) => onSearch(e.currentTarget.value)}
          />
        </div>

        <Switch>
          <Match when={todos.isError && !todos.data}>
            <div class="alert alert-error" role="alert">
              {errorMessage(todos.error)}{" "}
              <button type="button" class="link-button" onClick={() => void todos.refetch()}>
                {t("common.retry")}
              </button>
            </div>
          </Match>
          <Match when={!todos.data}>
            <ul class="todos skeleton" aria-busy="true">
              <For each={[1, 2, 3]}>{() => <li class="todo skeleton-row" />}</For>
            </ul>
          </Match>
          <Match when={todos.data!.results.length === 0}>
            <p class="empty">{list().q ? t("todos.emptySearch", { q: list().q }) : t("todos.empty")}</p>
          </Match>
          <Match when={todos.data}>
            <ul class="todos" classList={{ stale: todos.isPlaceholderData }}>
              <For each={todos.data!.results}>
                {(todo) => (
                  <TodoItem
                    todo={todo}
                    onToggle={() =>
                      update.mutate({ id: todo.id, changes: { is_done: !todo.is_done } }, { onError })
                    }
                    onEdit={() => setEditing(todo)}
                    onDelete={() =>
                      remove.mutate(todo.id, { onSuccess: () => toast(t("todos.deleted")), onError })
                    }
                  />
                )}
              </For>
            </ul>
          </Match>
        </Switch>

        <div class="list-footer">
          <Show when={pages() > 1}>
            <nav class="pagination" aria-label="Pagination">
              <button
                type="button"
                class="btn btn-sm btn-secondary"
                disabled={list().page <= 1}
                onClick={() => setParams({ page: list().page - 1 > 1 ? list().page - 1 : undefined })}
              >
                ← {t("todos.prev")}
              </button>
              <span class="muted">{t("todos.page", { page: list().page, pages: pages() })}</span>
              <button
                type="button"
                class="btn btn-sm btn-secondary"
                disabled={list().page >= pages()}
                onClick={() => setParams({ page: list().page + 1 })}
              >
                {t("todos.next")} →
              </button>
            </nav>
          </Show>
          <button
            type="button"
            class="link-button muted"
            disabled={clear.isPending}
            onClick={() =>
              clear.mutate(undefined, {
                onSuccess: (result) => toast(tp("todos.cleared", result.deleted)),
                onError,
              })
            }
          >
            {t("todos.clearCompleted")}
          </button>
        </div>
      </Show>

      <Show when={editing()} keyed>
        {(todo) => <TodoEditor todo={todo} onClose={() => setEditing(null)} />}
      </Show>
    </section>
  );
}
