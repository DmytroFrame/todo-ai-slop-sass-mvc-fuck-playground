# Build context: the repository root (build.rs embeds spec/db/migrations).
#   docker build -f backends/rust/Dockerfile .

# ---- build ----
FROM rust:1.99-slim-trixie AS build
WORKDIR /src
COPY spec/db/migrations spec/db/migrations
COPY backends/rust backends/rust
WORKDIR /src/backends/rust
RUN cargo test --release --locked && cargo build --release --locked

# ---- runtime ----
# TLS (Postgres, SMTP) uses rustls, so no OpenSSL is needed at runtime.
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --no-create-home taskly
COPY --from=build /src/backends/rust/target/release/taskly-api /usr/local/bin/taskly-api
USER taskly
ENV HOST=0.0.0.0 PORT=8080
EXPOSE 8080
CMD ["taskly-api", "serve"]
