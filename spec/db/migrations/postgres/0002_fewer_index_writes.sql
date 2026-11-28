-- Taskly schema, version 2 (PostgreSQL): fewer index and WAL writes on updates.
-- Mirrors ../sqlite/0002_fewer_index_writes.sql.

-- Toggling is_done no longer rewrites an index: one owner's tasks are few, the
-- owner index finds them and the status is filtered from those rows.
DROP INDEX todos_owner_done_idx;
CREATE INDEX todos_owner_idx ON todos (owner_id);

-- Free space on every page lets an update that changes no indexed column stay on its
-- page (a HOT update): no index entries and less WAL. Applies to pages written from
-- now on; existing tables fill up gradually (or rewrite them with VACUUM FULL).
ALTER TABLE todos SET (fillfactor = 90);
ALTER TABLE api_tokens SET (fillfactor = 90);
