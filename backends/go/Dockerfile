# Build context: the repository root (migrations are read from spec/ at runtime).
#   docker build -f backends/go/Dockerfile .

# ---- build ----
FROM golang:1.27-alpine AS build
WORKDIR /src/backends/go
COPY backends/go/go.mod backends/go/go.sum ./
RUN go mod download
COPY spec/db/migrations /src/spec/db/migrations
COPY backends/go .
# Pure Go (pgx, modernc.org/sqlite): a static binary, no cgo.
ENV CGO_ENABLED=0
RUN go vet ./... && go test ./... \
    && go build -trimpath -ldflags="-s -w" -o /out/taskly-api ./cmd/taskly-api \
    && mkdir -p /out/data

# ---- runtime ----
# Static binary: distroless "static" has CA certificates (SMTP TLS) and nothing else.
FROM gcr.io/distroless/static-debian12:nonroot
COPY --from=build /out/taskly-api /usr/local/bin/taskly-api
COPY spec/db/migrations /app/spec/db/migrations
# A writable /data for SQLite (DATABASE_URL=sqlite:////data/taskly.sqlite3) on a named volume.
COPY --from=build --chown=nonroot:nonroot /out/data /data
ENV TASKLY_SPEC_DIR=/app/spec HOST=0.0.0.0 PORT=8080
USER nonroot
EXPOSE 8080
CMD ["taskly-api", "serve"]
