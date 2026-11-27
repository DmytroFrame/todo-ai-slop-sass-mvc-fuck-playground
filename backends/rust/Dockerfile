# ---- build ----
FROM rust:1.99-slim-bookworm AS build
WORKDIR /src
COPY Cargo.toml Cargo.lock rustfmt.toml ./
COPY migrations migrations
COPY src src
RUN cargo test --release --locked && cargo build --release --locked

# ---- runtime ----
# TLS (Postgres, SMTP) uses rustls, so no OpenSSL is needed at runtime.
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --no-create-home taskly
COPY --from=build /src/target/release/taskly-api /usr/local/bin/taskly-api
USER taskly
ENV HOST=0.0.0.0 PORT=8080
EXPOSE 8080
CMD ["taskly-api", "serve"]
