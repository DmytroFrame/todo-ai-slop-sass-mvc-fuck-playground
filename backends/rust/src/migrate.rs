//! Migration runner for spec/db/migrations/postgres (embedded by build.rs).
//! Protocol: spec/db/schema.md, "Migrations".

use sqlx::PgPool;

use crate::crypto::sha256_hex;

pub struct Migration {
    pub version: i32,
    pub name: &'static str,
    pub sql: &'static str,
}

include!(concat!(env!("OUT_DIR"), "/migrations.rs"));

/// Apply all pending migrations atomically; fails if an applied one was edited.
pub async fn run(pool: &PgPool) -> Result<(), String> {
    let err = |e: sqlx::Error| format!("migrations failed: {e}");
    let mut tx = pool.begin().await.map_err(err)?;
    // Concurrent runners (replicas, other backends) wait here.
    sqlx::query("SELECT pg_advisory_xact_lock(727274)")
        .execute(&mut *tx)
        .await
        .map_err(err)?;
    sqlx::raw_sql(
        "CREATE TABLE IF NOT EXISTS schema_migrations (
             version INTEGER PRIMARY KEY, name TEXT NOT NULL, checksum TEXT NOT NULL,
             applied_at TIMESTAMPTZ NOT NULL DEFAULT now())",
    )
    .execute(&mut *tx)
    .await
    .map_err(err)?;

    for m in MIGRATIONS {
        let checksum = sha256_hex(m.sql);
        let applied: Option<String> = sqlx::query_scalar("SELECT checksum FROM schema_migrations WHERE version = $1")
            .bind(m.version)
            .fetch_optional(&mut *tx)
            .await
            .map_err(err)?;
        match applied {
            Some(existing) if existing == checksum => continue,
            Some(_) => {
                return Err(format!(
                    "migration {:04}_{} was edited after being applied (checksum mismatch)",
                    m.version, m.name
                ));
            }
            None => {
                sqlx::raw_sql(m.sql)
                    .execute(&mut *tx)
                    .await
                    .map_err(|e| format!("migration {:04}_{} failed: {e}", m.version, m.name))?;
                sqlx::query("INSERT INTO schema_migrations (version, name, checksum) VALUES ($1, $2, $3)")
                    .bind(m.version)
                    .bind(m.name)
                    .bind(&checksum)
                    .execute(&mut *tx)
                    .await
                    .map_err(err)?;
                tracing::info!("applied migration {:04}_{}", m.version, m.name);
            }
        }
    }
    tx.commit().await.map_err(err)
}
