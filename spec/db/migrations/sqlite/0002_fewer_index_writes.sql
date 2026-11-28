-- Taskly schema, version 2 (SQLite): fewer index writes on updates.
-- Mirrors ../postgres/0002_fewer_index_writes.sql (fillfactor has no SQLite equivalent).

DROP INDEX todos_owner_done_idx;
CREATE INDEX todos_owner_idx ON todos (owner_id);
