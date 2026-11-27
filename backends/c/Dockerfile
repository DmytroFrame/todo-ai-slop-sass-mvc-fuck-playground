# Build context: the repository root (migrations are embedded from spec/).
#   docker build -f backends/c/Dockerfile .

# ---- build ----
# Debian trixie: OpenSSL 3.5 (Argon2id needs >= 3.2).
FROM debian:trixie-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake libpq-dev libsqlite3-dev libssl-dev libcurl4-openssl-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY spec/db/migrations spec/db/migrations
COPY backends/c backends/c
RUN cmake -S backends/c -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build -j"$(nproc)" \
    && ctest --test-dir build --output-on-failure

# ---- runtime ----
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
        libpq5 libsqlite3-0 libssl3t64 libcurl4t64 ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --no-create-home taskly
COPY --from=build /src/build/taskly-api /usr/local/bin/taskly-api
USER taskly
ENV HOST=0.0.0.0 PORT=8080
EXPOSE 8080
CMD ["taskly-api", "serve"]
