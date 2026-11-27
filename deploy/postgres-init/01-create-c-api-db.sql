-- Separate database for the C API (its own schema, independent of Django).
-- Runs only when the Postgres volume is initialized for the first time.
CREATE DATABASE taskly_c OWNER taskly;
