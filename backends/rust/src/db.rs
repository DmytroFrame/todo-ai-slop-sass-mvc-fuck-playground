//! Database access over PostgreSQL or SQLite (sqlx `Any` driver), chosen by DATABASE_URL.
//!
//! SQL is written once, in PostgreSQL syntax plus portable markers expanded per
//! engine at runtime — the same set as the C backend (backends/c/src/db.h):
//!
//! `@NOW`, `@TS(x)`, `@PLUS(x, '365 days')`, `@AGO('365 days')`, `@IN_SECS($n)`,
//! `@SECS_UNTIL(x)`, `@ILIKE(p)`, `@FOR_UPDATE`, `@FOR_UPDATE_OF(t)`, `@INT(x)`,
//! `@BOOL(x)`, `@DATE(x)`, `@DATE_TEXT(x)`.

use std::cell::Cell;
use std::collections::HashMap;
use std::sync::{Mutex, OnceLock};

use sqlx::any::{Any, AnyArguments, AnyRow, AnyTypeInfo, AnyValueRef};
use sqlx::error::BoxDynError;
use sqlx::query::{Query, QueryAs, QueryScalar};
use sqlx::{AnyPool, AssertSqlSafe, Decode, FromRow, Transaction, Type};

pub type Db = AnyPool;
pub type Conn = sqlx::AnyConnection;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Engine {
    Postgres,
    Sqlite,
}

static ENGINE: OnceLock<Engine> = OnceLock::new();

pub fn engine() -> Engine {
    *ENGINE.get().unwrap_or(&Engine::Postgres)
}

pub fn set_engine(database_url: &str) -> Result<Engine, String> {
    let engine = if database_url.starts_with("sqlite:///") {
        Engine::Sqlite
    } else if database_url.starts_with("postgres") {
        Engine::Postgres
    } else {
        return Err("DATABASE_URL must start with postgresql:// or sqlite:///".into());
    };
    let _ = ENGINE.set(engine);
    Ok(engine)
}

// ------------------------------------------------------------ dialect

fn unquote(arg: &str) -> &str {
    let arg = arg.trim();
    arg.strip_prefix('\'').and_then(|a| a.strip_suffix('\'')).unwrap_or(arg)
}

fn apply(out: &mut String, name: &str, a: &[String]) {
    let pg = engine() == Engine::Postgres;
    let s = match (name, a.len()) {
        ("NOW", 0) => (if pg {
            "now()"
        } else {
            "strftime('%Y-%m-%d %H:%M:%f', 'now')"
        })
        .to_string(),
        ("TS", 1) if pg => format!(
            "to_char(({}) AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
            a[0]
        ),
        ("TS", 1) => format!("strftime('%Y-%m-%dT%H:%M:%SZ', {})", a[0]),
        ("PLUS", 2) if pg => format!("(({}) + interval '{}')", a[0], unquote(&a[1])),
        ("PLUS", 2) => format!("strftime('%Y-%m-%d %H:%M:%f', {}, '+{}')", a[0], unquote(&a[1])),
        ("AGO", 1) if pg => format!("(now() - interval '{}')", unquote(&a[0])),
        ("AGO", 1) => format!("strftime('%Y-%m-%d %H:%M:%f', 'now', '-{}')", unquote(&a[0])),
        ("IN_SECS", 1) if pg => format!("(now() + make_interval(secs => ({})::int))", a[0]),
        ("IN_SECS", 1) => format!("strftime('%Y-%m-%d %H:%M:%f', 'now', '+' || ({}) || ' seconds')", a[0]),
        ("SECS_UNTIL", 1) if pg => format!("CEIL(EXTRACT(EPOCH FROM (({}) - now())))::int", a[0]),
        ("SECS_UNTIL", 1) => format!(
            "CAST((julianday({}) - julianday('now')) * 86400.0 + 0.999 AS INTEGER)",
            a[0]
        ),
        ("ILIKE", 1) if pg => format!("ILIKE {}", a[0]),
        ("ILIKE", 1) => format!("LIKE {} ESCAPE '\\'", a[0]),
        ("FOR_UPDATE", 0) => (if pg { "FOR UPDATE" } else { "" }).to_string(),
        ("FOR_UPDATE_OF", 1) => {
            if pg {
                format!("FOR UPDATE OF {}", a[0])
            } else {
                String::new()
            }
        }
        ("INT", 1) if pg => format!("({})::bigint", a[0]),
        ("BOOL", 1) if pg => format!("({})::boolean", a[0]),
        ("INT", 1) | ("BOOL", 1) => format!("CAST({} AS INTEGER)", a[0]),
        ("DATE", 1) => {
            if pg {
                format!("({})::date", a[0])
            } else {
                a[0].clone()
            }
        }
        ("DATE_TEXT", 1) => {
            if pg {
                format!("to_char({}, 'YYYY-MM-DD')", a[0])
            } else {
                a[0].clone()
            }
        }
        _ => panic!("sql: unknown marker @{name} with {} argument(s)", a.len()),
    };
    out.push_str(&s);
}

/// Expand the markers for the active engine.
pub fn expand(sql: &str) -> String {
    let b = sql.as_bytes();
    let mut out = String::with_capacity(sql.len() + 32);
    let mut i = 0;
    while i < b.len() {
        match b[i] {
            b'\'' => {
                // String literals are copied verbatim.
                let end = sql[i + 1..].find('\'').map_or(b.len(), |p| i + 1 + p + 1);
                out.push_str(&sql[i..end]);
                i = end;
            }
            b'@' if b.get(i + 1).is_some_and(u8::is_ascii_uppercase) => {
                let start = i + 1;
                i = start;
                while i < b.len() && (b[i].is_ascii_uppercase() || b[i] == b'_') {
                    i += 1;
                }
                let name = &sql[start..i];
                let mut args = Vec::new();
                if b.get(i) == Some(&b'(') {
                    let (mut depth, mut quoted, mut arg_start) = (0i32, false, i + 1);
                    i += 1;
                    while i < b.len() {
                        match b[i] {
                            b'\'' => quoted = !quoted,
                            _ if quoted => {}
                            b'(' => depth += 1,
                            b',' if depth == 0 => {
                                args.push(expand(&sql[arg_start..i]));
                                arg_start = i + 1;
                            }
                            b')' if depth == 0 => {
                                args.push(expand(&sql[arg_start..i]));
                                break;
                            }
                            b')' => depth -= 1,
                            _ => {}
                        }
                        i += 1;
                    }
                    i += 1;
                }
                apply(&mut out, name, &args);
            }
            _ => {
                let ch = sql[i..].chars().next().unwrap();
                out.push(ch);
                i += ch.len_utf8();
            }
        }
    }
    out
}

/// Expanded SQL for a static template, cached (templates are string literals).
fn cached(sql: &'static str) -> &'static str {
    static CACHE: OnceLock<Mutex<HashMap<usize, &'static str>>> = OnceLock::new();
    let mut cache = CACHE
        .get_or_init(Default::default)
        .lock()
        .unwrap_or_else(|e| e.into_inner());
    cache
        .entry(sql.as_ptr() as usize ^ (sql.len() << 48))
        .or_insert_with(|| Box::leak(expand(sql).into_boxed_str()))
}

pub fn query(sql: &'static str) -> Query<'static, Any, AnyArguments> {
    sqlx::query(cached(sql))
}

pub fn query_as<O>(sql: &'static str) -> QueryAs<'static, Any, O, AnyArguments>
where
    O: for<'r> FromRow<'r, AnyRow>,
{
    sqlx::query_as(cached(sql))
}

pub fn query_scalar<O>(sql: &'static str) -> QueryScalar<'static, Any, O, AnyArguments>
where
    (O,): for<'r> FromRow<'r, AnyRow>,
{
    sqlx::query_scalar(cached(sql))
}

/// For SQL assembled at runtime from audited constant pieces only.
pub fn query_as_dynamic<O>(sql: String) -> QueryAs<'static, Any, O, AnyArguments>
where
    O: for<'r> FromRow<'r, AnyRow>,
{
    sqlx::query_as(AssertSqlSafe(expand(&sql)))
}

pub fn query_scalar_dynamic<O>(sql: String) -> QueryScalar<'static, Any, O, AnyArguments>
where
    (O,): for<'r> FromRow<'r, AnyRow>,
{
    sqlx::query_scalar(AssertSqlSafe(expand(&sql)))
}

/// A write transaction. SQLite takes the write lock up front, so check-then-insert
/// sequences (plan limits) can't interleave.
pub async fn begin(db: &Db) -> sqlx::Result<Transaction<'static, Any>> {
    // Timed: waiting for a pooled connection here is database time too.
    match engine() {
        Engine::Postgres => db.begin().timed().await,
        Engine::Sqlite => db.begin_with("BEGIN IMMEDIATE").timed().await,
    }
}

// ------------------------------------------------------------ booleans

/// A boolean column: PostgreSQL returns BOOLEAN, SQLite INTEGER 0/1. Use with
/// `#[sqlx(try_from = "Flag")]` on `bool` fields.
pub struct Flag(pub bool);

impl From<Flag> for bool {
    fn from(flag: Flag) -> bool {
        flag.0
    }
}

impl Type<Any> for Flag {
    fn type_info() -> AnyTypeInfo {
        <bool as Type<Any>>::type_info()
    }

    fn compatible(ty: &AnyTypeInfo) -> bool {
        <bool as Type<Any>>::compatible(ty) || <i64 as Type<Any>>::compatible(ty)
    }
}

impl<'r> Decode<'r, Any> for Flag {
    fn decode(value: AnyValueRef<'r>) -> Result<Self, BoxDynError> {
        match <bool as Decode<Any>>::decode(value.clone()) {
            Ok(b) => Ok(Flag(b)),
            Err(_) => Ok(Flag(<i64 as Decode<Any>>::decode(value)? != 0)),
        }
    }
}

// --------------------------------------------------------- Server-Timing

/// Per-request time accounting, scoped around each request in server.rs.
#[derive(Default)]
pub struct Timing {
    /// Awaiting database calls (pool + execution), from `TimedExt`.
    pub wait_secs: Cell<f64>,
    pub awaits: Cell<u32>,
    /// Statement execution reported by sqlx (PostgreSQL; SQLite runs it on another thread).
    pub db_secs: Cell<f64>,
    pub queries: Cell<u32>,
    pub hash_secs: Cell<f64>,
}

tokio::task_local! {
    pub static TIMING: Timing;
}

/// Awaiting the database: includes waiting for a pooled connection (and, on SQLite,
/// for the connection's worker thread). See `TimedExt`.
pub struct TimedFuture<F> {
    inner: std::pin::Pin<Box<F>>,
    started: Option<std::time::Instant>,
}

impl<F: std::future::Future> std::future::Future for TimedFuture<F> {
    type Output = F::Output;

    fn poll(mut self: std::pin::Pin<&mut Self>, cx: &mut std::task::Context<'_>) -> std::task::Poll<F::Output> {
        let started = *self.started.get_or_insert_with(std::time::Instant::now);
        let poll = self.inner.as_mut().poll(cx);
        if poll.is_ready() {
            let secs = started.elapsed().as_secs_f64();
            let _ = TIMING.try_with(|t| {
                t.wait_secs.set(t.wait_secs.get() + secs);
                t.awaits.set(t.awaits.get() + 1);
            });
        }
        poll
    }
}

pub trait TimedExt: std::future::Future + Sized {
    /// Count this database call in the request's Server-Timing.
    fn timed(self) -> TimedFuture<Self> {
        TimedFuture {
            inner: Box::pin(self),
            started: None,
        }
    }
}

impl<F: std::future::Future> TimedExt for F {}

pub fn add_hash_time(secs: f64) {
    let _ = TIMING.try_with(|t| t.hash_secs.set(t.hash_secs.get() + secs));
}

/// Adds sqlx's per-statement execution time (`sqlx::query` events) to the request's Timing.
pub struct QueryTimingLayer;

impl<S: tracing::Subscriber> tracing_subscriber::Layer<S> for QueryTimingLayer {
    fn on_event(&self, event: &tracing::Event<'_>, _ctx: tracing_subscriber::layer::Context<'_, S>) {
        struct Elapsed(Option<f64>);
        impl tracing::field::Visit for Elapsed {
            fn record_f64(&mut self, field: &tracing::field::Field, value: f64) {
                if field.name() == "elapsed_secs" {
                    self.0 = Some(value);
                }
            }
            fn record_debug(&mut self, _: &tracing::field::Field, _: &dyn std::fmt::Debug) {}
        }
        let mut visitor = Elapsed(None);
        event.record(&mut visitor);
        if let Some(secs) = visitor.0 {
            let _ = TIMING.try_with(|t| {
                t.db_secs.set(t.db_secs.get() + secs);
                t.queries.set(t.queries.get() + 1);
            });
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn expands_markers_for_postgres() {
        // ENGINE defaults to Postgres in unit tests.
        assert_eq!(expand("SELECT @NOW"), "SELECT now()");
        assert_eq!(
            expand("@TS(@PLUS(s.last_used_at, '365 days'))"),
            "to_char((((s.last_used_at) + interval '365 days')) AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"
        );
        assert_eq!(expand("x @ILIKE($2) AND '@NOW'"), "x ILIKE $2 AND '@NOW'");
        assert_eq!(expand("@INT($1) = 0 @FOR_UPDATE"), "($1)::bigint = 0 FOR UPDATE");
    }
}
