// A task's writable fields and their validation (spec/README.md §3).

import { bool, num, text, type Row } from "../../core/db";
import { FieldErrors } from "../../core/errors";
import type { JsonBody } from "../../core/http/body";
import * as validate from "../../core/validation";

export const WRITABLE = ["title", "notes", "priority", "due_date", "is_done"] as const;
const PRIORITIES = ["low", "medium", "high"] as const;

export const TODO_COLUMNS =
  "id, title, notes, priority, @DATE_TEXT(due_date) AS due_date, is_done, " +
  "@TS(completed_at) AS completed_at, @TS(created_at) AS created_at, @TS(updated_at) AS updated_at";

/** Same order as the other backends; qualified so the text aliases aren't sorted on. */
export const TODO_ORDER =
  "ORDER BY todos.is_done, todos.priority DESC, todos.due_date ASC NULLS LAST, todos.created_at DESC, todos.id DESC";

export interface TodoInput {
  title: string;
  notes: string;
  priority: number; // 1 low, 2 medium, 3 high
  dueDate: string | null;
  isDone: boolean;
}

export const emptyTodo = (): TodoInput => ({ title: "", notes: "", priority: 2, dueDate: null, isDone: false });

export const inputFromRow = (r: Row): TodoInput => ({
  title: String(r.title),
  notes: String(r.notes),
  priority: num(r.priority),
  dueDate: text(r.due_date),
  isDone: bool(r.is_done),
});

export function todoJson(r: Row) {
  return {
    id: num(r.id),
    title: String(r.title),
    notes: String(r.notes),
    priority: PRIORITIES[num(r.priority) - 1] ?? "medium",
    due_date: text(r.due_date),
    is_done: bool(r.is_done),
    completed_at: text(r.completed_at),
    created_at: String(r.created_at),
    updated_at: String(r.updated_at),
  };
}

/** Overlay the fields present in `body` and validate the result; all errors at once. */
export function applyTodo(base: TodoInput, body: JsonBody): TodoInput {
  const t = { ...base };
  const errors = new FieldErrors();

  if (body.has("title")) {
    const v = body.get("title");
    if (typeof v === "string" && !v.includes("\0")) t.title = v;
    else errors.add("title", "Must be a string.");
  }
  if (!errors.has("title")) {
    if (!t.title.trim()) errors.add("title", "This field is required.");
    else if (validate.length(t.title) > 200) errors.add("title", "Ensure this field has at most 200 characters.");
  }

  if (body.has("notes")) {
    const v = body.get("notes");
    if (v === null) t.notes = "";
    else if (typeof v !== "string" || v.includes("\0")) errors.add("notes", "Must be a string.");
    else if (validate.length(v) > 10_000) errors.add("notes", "Notes are too long.");
    else t.notes = v;
  }

  if (body.has("priority")) {
    const v = body.get("priority");
    const i = typeof v === "string" ? PRIORITIES.findIndex((p) => p === v.toLowerCase()) : -1;
    if (i >= 0) t.priority = i + 1;
    else errors.add("priority", "Use low, medium or high.");
  }

  if (body.has("due_date")) {
    const v = body.get("due_date");
    if (v === null) t.dueDate = null;
    else if (typeof v === "string" && validate.date(v)) t.dueDate = v;
    else errors.add("due_date", "Enter a valid date (YYYY-MM-DD).");
  }

  if (body.has("is_done")) {
    const v = body.get("is_done");
    if (typeof v === "boolean") t.isDone = v;
    else errors.add("is_done", "Must be a boolean.");
  }

  errors.check();
  return t;
}

/** Status filter → SQL condition: constant strings only, never user input. */
export function statusCondition(status: string | undefined): string | null {
  switch (status ?? "all") {
    case "all":
      return "TRUE";
    case "active":
      return "NOT is_done";
    case "done":
      return "is_done";
    case "overdue":
      return "NOT is_done AND due_date < CURRENT_DATE";
    default:
      return null;
  }
}
