// Portable SQL markers, expanded per engine — the same set as the C and Rust
// backends (see backends/c/src/db.h), so queries are written once:
//
//   @NOW                    current timestamp
//   @TS(x)                  render x as the API timestamp YYYY-MM-DDTHH:MM:SSZ
//   @PLUS(x, '365 days')    x + interval
//   @AGO('365 days')        now - interval
//   @IN_SECS($n)            now + $n seconds
//   @SECS_UNTIL(x)          whole seconds from now until x (rounded up)
//   @ILIKE(p)               case-insensitive LIKE p with backslash escapes
//   @FOR_UPDATE             row lock (PostgreSQL); SQLite locks the database instead
//   @FOR_UPDATE_OF(t)       same, for one table of a join
//   @INT(x) @BOOL(x)        casts of parameters
//   @DATE(x) @DATE_TEXT(x)  date parameter / date column as YYYY-MM-DD

export type Engine = "postgres" | "sqlite";

const unquote = (arg: string) => arg.trim().replace(/^'(.*)'$/, "$1");

function apply(engine: Engine, name: string, a: string[]): string {
  const pg = engine === "postgres";
  const sig = `${name}/${a.length}`;
  switch (sig) {
    case "NOW/0":
      return pg ? "now()" : "strftime('%Y-%m-%d %H:%M:%f', 'now')";
    case "TS/1":
      return pg
        ? `to_char((${a[0]}) AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"')`
        : `strftime('%Y-%m-%dT%H:%M:%SZ', ${a[0]})`;
    case "PLUS/2":
      return pg
        ? `((${a[0]}) + interval '${unquote(a[1]!)}')`
        : `strftime('%Y-%m-%d %H:%M:%f', ${a[0]}, '+${unquote(a[1]!)}')`;
    case "AGO/1":
      return pg ? `(now() - interval '${unquote(a[0]!)}')` : `strftime('%Y-%m-%d %H:%M:%f', 'now', '-${unquote(a[0]!)}')`;
    case "IN_SECS/1":
      return pg
        ? `(now() + make_interval(secs => (${a[0]})::int))`
        : `strftime('%Y-%m-%d %H:%M:%f', 'now', '+' || (${a[0]}) || ' seconds')`;
    case "SECS_UNTIL/1":
      return pg
        ? `CEIL(EXTRACT(EPOCH FROM ((${a[0]}) - now())))::int`
        : `CAST((julianday(${a[0]}) - julianday('now')) * 86400.0 + 0.999 AS INTEGER)`;
    case "ILIKE/1":
      return pg ? `ILIKE ${a[0]}` : `LIKE ${a[0]} ESCAPE '\\'`;
    case "FOR_UPDATE/0":
      return pg ? "FOR UPDATE" : "";
    case "FOR_UPDATE_OF/1":
      return pg ? `FOR UPDATE OF ${a[0]}` : "";
    case "INT/1":
      return pg ? `(${a[0]})::bigint` : `CAST(${a[0]} AS INTEGER)`;
    case "BOOL/1":
      return pg ? `(${a[0]})::boolean` : `CAST(${a[0]} AS INTEGER)`;
    case "DATE/1":
      return pg ? `(${a[0]})::date` : a[0]!;
    case "DATE_TEXT/1":
      return pg ? `to_char(${a[0]}, 'YYYY-MM-DD')` : a[0]!;
    default:
      throw new Error(`sql: unknown marker @${name} with ${a.length} argument(s)`);
  }
}

/** Expand the markers for `engine`. String literals are copied verbatim. */
export function expand(sql: string, engine: Engine): string {
  let out = "";
  let i = 0;
  while (i < sql.length) {
    const ch = sql[i]!;
    if (ch === "'") {
      const end = sql.indexOf("'", i + 1);
      const stop = end < 0 ? sql.length : end + 1;
      out += sql.slice(i, stop);
      i = stop;
    } else if (ch === "@" && /[A-Z]/.test(sql[i + 1] ?? "")) {
      let j = i + 1;
      while (j < sql.length && /[A-Z_]/.test(sql[j]!)) j++;
      const name = sql.slice(i + 1, j);
      const args: string[] = [];
      if (sql[j] === "(") {
        let depth = 0;
        let quoted = false;
        let start = j + 1;
        for (j = j + 1; j < sql.length; j++) {
          const c = sql[j];
          if (c === "'") quoted = !quoted;
          else if (quoted) continue;
          else if (c === "(") depth++;
          else if (c === "," && depth === 0) {
            args.push(expand(sql.slice(start, j), engine));
            start = j + 1;
          } else if (c === ")" && depth === 0) {
            args.push(expand(sql.slice(start, j), engine));
            break;
          } else if (c === ")") depth--;
        }
        j++;
      }
      out += apply(engine, name, args);
      i = j;
    } else {
      out += ch;
      i++;
    }
  }
  return out;
}
