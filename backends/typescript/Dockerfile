# Build context: the repository root (migrations are read from spec/ at runtime).
#   docker build -f backends/typescript/Dockerfile .
FROM oven/bun:1.4.4-slim
WORKDIR /app/backends/typescript
COPY backends/typescript/package.json backends/typescript/bun.lock ./
RUN bun install --frozen-lockfile --production
COPY spec/db/migrations /app/spec/db/migrations
COPY backends/typescript .
RUN bun test
ENV TASKLY_SPEC_DIR=/app/spec HOST=0.0.0.0 PORT=8080
USER bun
EXPOSE 8080
CMD ["bin/taskly-api", "serve"]
