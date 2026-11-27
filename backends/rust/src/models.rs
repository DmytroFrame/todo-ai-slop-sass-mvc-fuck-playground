//! Users.

use crate::db::{self, Flag, TimedExt};
use serde_json::{Value, json};
use sqlx::FromRow;

/// Render a timestamp column the way the spec requires (`YYYY-MM-DDTHH:MM:SSZ`).
#[macro_export]
macro_rules! sql_ts {
    ($expr:literal) => {
        concat!("@TS(", $expr, ")")
    };
}

/// Columns for `User`.
#[macro_export]
macro_rules! user_columns {
    () => {
        concat!(
            "id, email, full_name, email_verified, plan, is_admin, is_active, ",
            $crate::sql_ts!("created_at"),
            " AS created_at"
        )
    };
}

#[derive(Debug, Clone, FromRow)]
pub struct User {
    pub id: i64,
    pub email: String,
    pub full_name: String,
    #[sqlx(try_from = "Flag")]
    pub email_verified: bool,
    pub plan: String,
    #[sqlx(try_from = "Flag")]
    pub is_admin: bool,
    #[sqlx(try_from = "Flag")]
    pub is_active: bool,
    pub created_at: String,
}

impl User {
    pub async fn load<'e>(db: impl sqlx::Executor<'e, Database = sqlx::Any>, id: i64) -> sqlx::Result<Option<User>> {
        db::query_as(concat!("SELECT ", user_columns!(), " FROM users WHERE id = $1"))
            .bind(id)
            .fetch_optional(db)
            .timed()
            .await
    }

    pub fn to_json(&self) -> Value {
        json!({
            "id": self.id,
            "email": self.email,
            "full_name": self.full_name,
            "email_verified": self.email_verified,
            "plan": self.plan,
            "is_admin": self.is_admin,
            "created_at": self.created_at,
        })
    }
}

pub fn now_unix() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs() as i64)
        .unwrap_or(0)
}
