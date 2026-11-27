# ---- build ----
FROM node:24-alpine AS build
WORKDIR /app
COPY web/package.json web/package-lock.json ./
RUN npm ci
COPY openapi /openapi
COPY web/ ./
# gen:api reads ../openapi/taskly.yaml, i.e. /openapi
RUN npm run build && npm test

# ---- runtime ----
FROM nginx:stable-alpine
COPY web/docker/security-headers.conf /etc/nginx/snippets/security-headers.conf
COPY web/docker/default.conf.template /etc/nginx/templates/default.conf.template
COPY --from=build /app/dist /usr/share/nginx/html
ENV API_UPSTREAM=api-rs:8080
EXPOSE 80
