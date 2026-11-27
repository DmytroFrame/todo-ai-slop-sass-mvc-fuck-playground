# Build context: the repository root (types are generated from spec/api/openapi.yaml).
#   docker build -f frontend/Dockerfile .

# ---- build ----
FROM node:24-alpine AS build
WORKDIR /src/frontend
COPY frontend/package.json frontend/package-lock.json ./
RUN npm ci
COPY spec/api /src/spec/api
COPY frontend/ ./
RUN npm run build && npm test

# ---- runtime ----
FROM nginx:stable-alpine
COPY frontend/docker/security-headers.conf /etc/nginx/snippets/security-headers.conf
COPY frontend/docker/default.conf.template /etc/nginx/templates/default.conf.template
COPY --from=build /src/frontend/dist /usr/share/nginx/html
ENV API_UPSTREAM=api-rs:8080
EXPOSE 80
