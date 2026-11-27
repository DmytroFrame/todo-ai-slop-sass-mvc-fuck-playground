import {
  type QueryClient,
  keepPreviousData,
  useMutation,
  useQuery,
  useQueryClient,
} from "@tanstack/solid-query";

import { api } from "~/api/client";
import { unwrap } from "~/api/errors";
import type { components } from "~/api/schema";

import { keys as accountKeys } from "../account/queries";
import { refetchAfterMutation } from "~/api/refetch";

export type Todo = components["schemas"]["Todo"];
export type TodoPage = components["schemas"]["TodoPage"];
export type TodoStatus = components["schemas"]["TodoStatus"];
export type TodoWrite = components["schemas"]["TodoWrite"];
export type Priority = components["schemas"]["Priority"];

export const PAGE_SIZE = 50;
export const STATUSES: TodoStatus[] = ["active", "all", "done", "overdue"];

export interface ListParams {
  status: TodoStatus;
  q: string;
  page: number;
}

export const todoKeys = {
  all: ["todos"] as const,
  list: (params: ListParams) => ["todos", params] as const,
};

export function useTodos(params: () => ListParams, enabled: () => boolean) {
  return useQuery(() => ({
    queryKey: todoKeys.list(params()),
    queryFn: async () => {
      const { status, q, page } = params();
      return unwrap(
        await api.GET("/api/v1/todos", {
          params: { query: { status, q: q || undefined, limit: PAGE_SIZE, offset: (page - 1) * PAGE_SIZE } },
        }),
      );
    },
    enabled: enabled(),
    // Keep showing the current page while the next filter/page loads: no flicker.
    placeholderData: keepPreviousData,
  }));
}

type Snapshot = [readonly unknown[], TodoPage | undefined][];

/** Apply `update` to every cached todo list; returns a snapshot for rollback. */
async function patchLists(queryClient: QueryClient, update: (page: TodoPage) => TodoPage): Promise<Snapshot> {
  await queryClient.cancelQueries({ queryKey: todoKeys.all });
  const snapshot = queryClient.getQueriesData<TodoPage>({ queryKey: todoKeys.all });
  queryClient.setQueriesData<TodoPage>({ queryKey: todoKeys.all }, (page) => (page ? update(page) : page));
  return snapshot;
}

function rollback(queryClient: QueryClient, snapshot: Snapshot | undefined) {
  snapshot?.forEach(([key, data]) => queryClient.setQueryData(key, data));
}

function settle(queryClient: QueryClient) {
  void refetchAfterMutation(queryClient, todoKeys.all);
  void refetchAfterMutation(queryClient, accountKeys.me); // usage counter
}

let tempId = -1;

export function useCreateTodo(currentList: () => ListParams) {
  const queryClient = useQueryClient();
  return useMutation(() => ({
    mutationFn: async (body: TodoWrite & { title: string }) =>
      unwrap(await api.POST("/api/v1/todos", { body })),
    onMutate: async (body) => {
      const now = new Date().toISOString();
      const optimistic: Todo = {
        id: tempId--,
        title: body.title,
        notes: body.notes ?? "",
        priority: body.priority ?? "medium",
        due_date: body.due_date ?? null,
        is_done: false,
        completed_at: null,
        created_at: now,
        updated_at: now,
      };
      // Show it at the top of the list the user is looking at, if it belongs there.
      const key = todoKeys.list(currentList());
      await queryClient.cancelQueries({ queryKey: key });
      const previous = queryClient.getQueryData<TodoPage>(key);
      const { status, q, page } = currentList();
      if (previous && page === 1 && !q && (status === "all" || status === "active")) {
        queryClient.setQueryData<TodoPage>(key, {
          ...previous,
          count: previous.count + 1,
          results: [optimistic, ...previous.results],
        });
      }
      return { snapshot: [[key, previous]] as Snapshot };
    },
    onError: (_error, _body, context) => rollback(queryClient, context?.snapshot),
    onSettled: () => settle(queryClient),
  }));
}

export function useUpdateTodo() {
  const queryClient = useQueryClient();
  return useMutation(() => ({
    mutationFn: async ({ id, changes }: { id: number; changes: TodoWrite }) =>
      unwrap(await api.PATCH("/api/v1/todos/{id}", { params: { path: { id } }, body: changes })),
    onMutate: async ({ id, changes }) => ({
      snapshot: await patchLists(queryClient, (page) => ({
        ...page,
        results: page.results.map((todo) =>
          todo.id === id
            ? {
                ...todo,
                ...changes,
                notes: changes.notes ?? todo.notes,
                completed_at:
                  changes.is_done === undefined
                    ? todo.completed_at
                    : changes.is_done
                      ? new Date().toISOString()
                      : null,
              }
            : todo,
        ),
      })),
    }),
    onError: (_error, _vars, context) => rollback(queryClient, context?.snapshot),
    onSettled: () => settle(queryClient),
  }));
}

export function useDeleteTodo() {
  const queryClient = useQueryClient();
  return useMutation(() => ({
    mutationFn: async (id: number) =>
      unwrap(await api.DELETE("/api/v1/todos/{id}", { params: { path: { id } } })),
    onMutate: async (id) => ({
      snapshot: await patchLists(queryClient, (page) => {
        const results = page.results.filter((todo) => todo.id !== id);
        return { ...page, results, count: page.count - (page.results.length - results.length) };
      }),
    }),
    onError: (_error, _id, context) => rollback(queryClient, context?.snapshot),
    onSettled: () => settle(queryClient),
  }));
}

export function useClearCompleted() {
  const queryClient = useQueryClient();
  return useMutation(() => ({
    mutationFn: async () => unwrap(await api.POST("/api/v1/todos/clear-completed")),
    onSettled: () => settle(queryClient),
  }));
}
