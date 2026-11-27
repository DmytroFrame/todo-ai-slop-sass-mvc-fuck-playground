# Build context: the repository root (migrations are read from spec/ at runtime).
#   docker build -f backends/django/Dockerfile .
FROM python:3.13-slim
ENV PYTHONDONTWRITEBYTECODE=1 PYTHONUNBUFFERED=1 TASKLY_SPEC_DIR=/app/spec PYTHON=python
WORKDIR /app/backends/django
COPY backends/django/requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt && useradd --system --no-create-home taskly
COPY spec/db/migrations /app/spec/db/migrations
COPY backends/django .
RUN DEBUG=1 python manage.py test api
USER taskly
ENV HOST=0.0.0.0 PORT=8080
EXPOSE 8080
CMD ["bin/taskly-api", "serve"]
