/*
 * Todo CRUD. Accessible with a JWT or a personal API token; requires a verified email.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "db.h"
#include "handlers.h"
#include "plans.h"
#include "util.h"
#include "validate.h"

#define MAX_TITLE 200
#define MAX_NOTES 10000
#define TODO_COLUMNS                                                                    \
    "id, title, notes, priority, @DATE_TEXT(due_date) AS due_date, is_done, " \
    SQL_TS("completed_at") " AS completed_at, " SQL_TS("created_at") " AS created_at, "  \
    SQL_TS("updated_at") " AS updated_at"

/* The spec's ordering. Qualified: the selected text aliases must not be sorted on. */
#define TODO_ORDER                                                                           \
    "ORDER BY todos.is_done, todos.priority DESC, todos.due_date ASC NULLS LAST, " \
    "todos.created_at DESC, todos.id DESC"

static const char *const PRIORITY_NAMES[] = {NULL, "low", "medium", "high"};

static const char *const WRITABLE_FIELDS[] = {"title", "notes", "priority", "due_date", "is_done", NULL};

typedef struct {
    const char *title;
    const char *notes;
    int priority;
    const char *due_date;  /* NULL means no due date */
    bool is_done;
} todo_input_t;

static cJSON *todo_to_json(const db_result_t *r, int row) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "id", (double)db_int(r, row, "id"));
    cJSON_AddStringToObject(o, "title", db_str(r, row, "title"));
    cJSON_AddStringToObject(o, "notes", db_str(r, row, "notes"));
    long long p = db_int(r, row, "priority");
    cJSON_AddStringToObject(o, "priority", (p >= 1 && p <= 3) ? PRIORITY_NAMES[p] : "medium");
    const char *due = db_str(r, row, "due_date");
    if (due) cJSON_AddStringToObject(o, "due_date", due);
    else cJSON_AddNullToObject(o, "due_date");
    cJSON_AddBoolToObject(o, "is_done", db_bool(r, row, "is_done"));
    const char *completed = db_str(r, row, "completed_at");
    if (completed) cJSON_AddStringToObject(o, "completed_at", completed);
    else cJSON_AddNullToObject(o, "completed_at");
    cJSON_AddStringToObject(o, "created_at", db_str(r, row, "created_at"));
    cJSON_AddStringToObject(o, "updated_at", db_str(r, row, "updated_at"));
    return o;
}

static void add_field_error(cJSON **errors, const char *field, const char *message) {
    if (!*errors) *errors = cJSON_CreateObject();
    cJSON *list = cJSON_AddArrayToObject(*errors, field);
    cJSON_AddItemToArray(list, cJSON_CreateString(message));
}

/*
 * Overlay fields present in `body` onto `in` and validate the result.
 * Returns false after responding 400 with all field errors.
 */
static bool apply_input(ctx_t *ctx, const cJSON *body, todo_input_t *in) {
    cJSON *errors = NULL;
    const cJSON *item;

    if ((item = cJSON_GetObjectItemCaseSensitive(body, "title"))) {
        if (!cJSON_IsString(item) || !utf8_valid(item->valuestring)) {
            add_field_error(&errors, "title", "Must be a string.");
        } else {
            in->title = item->valuestring;
        }
    }
    if (!errors || !cJSON_GetObjectItemCaseSensitive(errors, "title")) {
        size_t len = in->title ? utf8_length(in->title) : 0;
        bool blank = true;
        for (const char *p = in->title; p && *p; p++) {
            if (*p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') blank = false;
        }
        if (!in->title || blank) add_field_error(&errors, "title", "This field is required.");
        else if (len > MAX_TITLE) add_field_error(&errors, "title", "Ensure this field has at most 200 characters.");
    }

    if ((item = cJSON_GetObjectItemCaseSensitive(body, "notes"))) {
        if (cJSON_IsNull(item)) in->notes = "";
        else if (!cJSON_IsString(item) || !utf8_valid(item->valuestring)) add_field_error(&errors, "notes", "Must be a string.");
        else if (utf8_length(item->valuestring) > MAX_NOTES) add_field_error(&errors, "notes", "Notes are too long.");
        else in->notes = item->valuestring;
    }

    if ((item = cJSON_GetObjectItemCaseSensitive(body, "priority"))) {
        int p = 0;
        for (int i = 1; i <= 3 && cJSON_IsString(item); i++) {
            if (str_eq_nocase(item->valuestring, PRIORITY_NAMES[i])) p = i;
        }
        if (p) in->priority = p;
        else add_field_error(&errors, "priority", "Use low, medium or high.");
    }

    if ((item = cJSON_GetObjectItemCaseSensitive(body, "due_date"))) {
        if (cJSON_IsNull(item)) in->due_date = NULL;
        else if (cJSON_IsString(item) && validate_date(item->valuestring)) in->due_date = item->valuestring;
        else add_field_error(&errors, "due_date", "Enter a valid date (YYYY-MM-DD).");
    }

    if ((item = cJSON_GetObjectItemCaseSensitive(body, "is_done"))) {
        if (cJSON_IsBool(item)) in->is_done = cJSON_IsTrue(item);
        else add_field_error(&errors, "is_done", "Must be a boolean.");
    }

    if (errors) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "error", "Invalid data.");
        cJSON_AddItemToObject(o, "fields", errors);
        respond_json(ctx, 400, o);
        return false;
    }
    return true;
}

static void owner_str(const ctx_t *ctx, char out[24]) {
    snprintf(out, 24, "%lld", (long long)ctx->user.id);
}

/* Status filter → SQL condition (constant strings only, never user input). */
static const char *status_condition(const char *status) {
    if (!status || strcmp(status, "all") == 0) return "TRUE";
    if (strcmp(status, "active") == 0) return "NOT is_done";
    if (strcmp(status, "done") == 0) return "is_done";
    if (strcmp(status, "overdue") == 0) return "NOT is_done AND due_date < CURRENT_DATE";
    return NULL;
}

/* GET /todos?status=&q=&limit=&offset= */
void h_todos_list(ctx_t *ctx) {
    const char *status = http_query(ctx->req, "status");
    const char *cond = status_condition(status);
    if (!cond) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "error", "Invalid status filter.");
        cJSON *allowed = cJSON_AddArrayToObject(o, "allowed");
        const char *names[] = {"all", "active", "done", "overdue"};
        for (int i = 0; i < 4; i++) cJSON_AddItemToArray(allowed, cJSON_CreateString(names[i]));
        respond_json(ctx, 400, o);
        return;
    }
    int limit, offset;
    if (!query_paging(ctx, &limit, &offset)) return;
    const char *q = http_query(ctx->req, "q");
    if (q && !utf8_valid(q)) {
        respond_error(ctx, 400, "Invalid search query.");
        return;
    }
    char *pattern = like_pattern(q ? q : "");

    char owner[24], lim[16], off[16];
    owner_str(ctx, owner);
    snprintf(lim, sizeof lim, "%d", limit);
    snprintf(off, sizeof off, "%d", offset);
    const char *params[] = {owner, pattern, lim, off};

    char *where = xasprintf("owner_id = $1 AND (%s) AND (title @ILIKE($2) OR notes @ILIKE($2))", cond);
    char *count_sql = xasprintf("SELECT count(*) AS n FROM todos WHERE %s", where);
    char *list_sql = xasprintf("SELECT " TODO_COLUMNS " FROM todos WHERE %s " TODO_ORDER " LIMIT $3 OFFSET $4", where);

    db_result_t *count = db_query(ctx->db, count_sql, 2, params);
    db_result_t *rows = count ? db_query(ctx->db, list_sql, 4, params) : NULL;
    if (count && rows) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "count", (double)db_int(count, 0, "n"));
        cJSON_AddNumberToObject(o, "limit", limit);
        cJSON_AddNumberToObject(o, "offset", offset);
        cJSON *results = cJSON_AddArrayToObject(o, "results");
        for (int i = 0; i < db_rows(rows); i++) cJSON_AddItemToArray(results, todo_to_json(rows, i));
        respond_json(ctx, 200, o);
    } else {
        respond_server_error(ctx);
    }
    if (count) db_result_free(count);
    if (rows) db_result_free(rows);
    free(where);
    free(count_sql);
    free(list_sql);
    free(pattern);
}

/* POST /todos */
void h_todos_create(ctx_t *ctx) {
    cJSON *body = read_json_body(ctx, WRITABLE_FIELDS);
    if (!body) return;
    todo_input_t in = {.title = NULL, .notes = "", .priority = 2, .due_date = NULL, .is_done = false};
    if (!apply_input(ctx, body, &in)) {
        cJSON_Delete(body);
        return;
    }

    char owner[24];
    owner_str(ctx, owner);
    const char *lock_params[] = {owner};
    const plan_t *plan = plan_get(ctx->user.plan);

    /* Lock the user row so concurrent creates can't exceed the plan limit. */
    db_result_t *count = NULL;
    bool ok = db_begin(ctx->db) &&
              db_exec(ctx->db, "SELECT 1 FROM users WHERE id = $1 @FOR_UPDATE", 1, lock_params) &&
              (count = db_query(ctx->db, "SELECT count(*) AS n FROM todos WHERE owner_id = $1", 1, lock_params));
    if (!ok) {
        respond_server_error(ctx);
    } else if (plan->max_todos >= 0 && db_int(count, 0, "n") >= plan->max_todos) {
        char *msg = xasprintf("Your %s plan allows up to %d tasks. Upgrade to Pro or delete some tasks.",
                              plan->name, plan->max_todos);
        respond_error_code(ctx, 403, "plan_limit_reached", msg);
        free(msg);
    } else {
        char prio[4];
        snprintf(prio, sizeof prio, "%d", in.priority);
        const char *params[] = {owner, in.title, in.notes, prio, in.due_date, in.is_done ? "1" : "0"};
        db_result_t *r = db_query(ctx->db,
                               "INSERT INTO todos(owner_id, title, notes, priority, due_date, is_done, completed_at) "
                               "VALUES ($1, $2, $3, $4, @DATE($5), @BOOL($6), CASE WHEN @BOOL($6) THEN @NOW END) "
                               "RETURNING " TODO_COLUMNS,
                               6, params);
        if (r && db_commit(ctx->db)) respond_json(ctx, 201, todo_to_json(r, 0));
        else respond_server_error(ctx);
        if (r) db_result_free(r);
    }
    if (count) db_result_free(count);
    if (db_in_transaction(ctx->db)) db_rollback(ctx->db);
    cJSON_Delete(body);
}

static db_result_t *fetch_todo(ctx_t *ctx, const char *id) {
    char owner[24];
    owner_str(ctx, owner);
    const char *params[] = {id, owner};
    return db_query(ctx->db, "SELECT " TODO_COLUMNS " FROM todos WHERE id = $1 AND owner_id = $2", 2, params);
}

/* GET /todos/:id */
void h_todos_get(ctx_t *ctx) {
    char id[24];
    if (!path_id(ctx, "id", id)) return;
    db_result_t *r = fetch_todo(ctx, id);
    if (!r) respond_server_error(ctx);
    else if (db_rows(r) == 0) respond_not_found(ctx);
    else respond_json(ctx, 200, todo_to_json(r, 0));
    if (r) db_result_free(r);
}

/* PATCH /todos/:id — only the fields sent are changed. */
void h_todos_update(ctx_t *ctx) {
    char id[24];
    if (!path_id(ctx, "id", id)) return;
    cJSON *body = read_json_body(ctx, WRITABLE_FIELDS);
    if (!body) return;

    db_result_t *cur = fetch_todo(ctx, id);
    if (!cur) {
        respond_server_error(ctx);
        cJSON_Delete(body);
        return;
    }
    if (db_rows(cur) == 0) {
        respond_not_found(ctx);
        db_result_free(cur);
        cJSON_Delete(body);
        return;
    }

    todo_input_t in = {
        .title = db_str(cur, 0, "title"),
        .notes = db_str(cur, 0, "notes"),
        .priority = (int)db_int(cur, 0, "priority"),
        .due_date = db_str(cur, 0, "due_date"),
        .is_done = db_bool(cur, 0, "is_done"),
    };
    if (apply_input(ctx, body, &in)) {
        char owner[24], prio[4];
        owner_str(ctx, owner);
        snprintf(prio, sizeof prio, "%d", in.priority);
        const char *params[] = {id, owner, in.title, in.notes, prio, in.due_date, in.is_done ? "1" : "0"};
        db_result_t *r = db_query(ctx->db,
                               "UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = $6, "
                               "  completed_at = CASE WHEN @BOOL($7) = is_done THEN completed_at "
                               "                      WHEN @BOOL($7) THEN @NOW END, "
                               "  is_done = @BOOL($7), updated_at = @NOW "
                               "WHERE id = $1 AND owner_id = $2 RETURNING " TODO_COLUMNS,
                               7, params);
        if (!r) respond_server_error(ctx);
        else if (db_rows(r) == 0) respond_not_found(ctx);
        else respond_json(ctx, 200, todo_to_json(r, 0));
        if (r) db_result_free(r);
    }
    db_result_free(cur);
    cJSON_Delete(body);
}

/* DELETE /todos/:id */
void h_todos_delete(ctx_t *ctx) {
    char id[24], owner[24];
    if (!path_id(ctx, "id", id)) return;
    owner_str(ctx, owner);
    const char *params[] = {id, owner};
    db_result_t *r = db_query(ctx->db, "DELETE FROM todos WHERE id = $1 AND owner_id = $2", 2, params);
    if (!r) {
        respond_server_error(ctx);
        return;
    }
    bool deleted = db_affected(r) == 1;
    db_result_free(r);
    if (deleted) respond_no_content(ctx);
    else respond_not_found(ctx);
}

/* POST /todos/clear-completed */
void h_todos_clear_completed(ctx_t *ctx) {
    char owner[24];
    owner_str(ctx, owner);
    const char *params[] = {owner};
    db_result_t *r = db_query(ctx->db, "DELETE FROM todos WHERE owner_id = $1 AND is_done", 1, params);
    if (!r) {
        respond_server_error(ctx);
        return;
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "deleted", (double)db_affected(r));
    db_result_free(r);
    respond_json(ctx, 200, o);
}
