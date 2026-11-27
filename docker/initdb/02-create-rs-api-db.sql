-- Separate database for the Rust API (same schema as the C API, its own data).
-- Runs only when the Postgres volume is initialized for the first time.
CREATE DATABASE taskly_rs OWNER taskly;
