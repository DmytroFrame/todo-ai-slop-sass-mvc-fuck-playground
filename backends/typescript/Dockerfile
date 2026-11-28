# The Bun image: Bun + Elysia (default) or Bun + Express, chosen by the command.
# Build context: the repository root (migrations are read from spec/ at runtime).
#   docker build -f backends/typescript/Dockerfile .
#   docker run IMAGE                                       Bun + Elysia
#   docker run IMAGE bin/taskly-api-bun-express serve      Bun + Express
FROM oven/bun:1.4.4-slim
WORKDIR /app/backends/typescript
COPY backends/typescript/package.json backends/typescript/bun.lock ./
RUN bun install --frozen-lockfile --production
COPY spec/db/migrations /app/spec/db/migrations
COPY backends/typescript .
RUN rm -rf dist && bun test
ENV TASKLY_SPEC_DIR=/app/spec HOST=0.0.0.0 PORT=8080
USER bun
EXPOSE 8080
CMD ["bin/taskly-api", "serve"]
