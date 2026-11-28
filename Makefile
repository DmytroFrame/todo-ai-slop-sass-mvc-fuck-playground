# Taskly: one entry point for building and testing everything.
#   make help

PG_URL ?= postgresql://localhost:5432
DJANGO_PY := backends/django/.venv/bin/python

.PHONY: help build build-c build-rust build-django build-go build-ts build-frontend \
        test unit spec-check conformance conformance-sqlite e2e up clean

help:
	@echo "make build               build every backend and the frontend"
	@echo "make unit                unit tests of every component"
	@echo "make spec-check          PostgreSQL and SQLite migrations describe the same schema"
	@echo "make conformance         all backends vs spec/conformance, plus interop on one database"
	@echo "make conformance-sqlite  the same on SQLite"
	@echo "make e2e                 browser tests of the frontend against every backend"
	@echo "make test                all of the above"
	@echo "make up                  docker compose up --build (http://localhost:3000)"
	@echo "PG_URL=$(PG_URL) (scratch databases ending in _test are created there)"

build: build-c build-rust build-go build-django build-ts build-frontend

build-c:
	cmake -S backends/c -B backends/c/build -DCMAKE_BUILD_TYPE=Release && cmake --build backends/c/build -j

build-rust:
	cd backends/rust && cargo build --release

build-django:
	test -x $(DJANGO_PY) || python3 -m venv backends/django/.venv
	$(DJANGO_PY) -m pip install -q -r backends/django/requirements.txt

build-go:
	cd backends/go && go build -o build/taskly-api ./cmd/taskly-api

build-ts:
	cd backends/typescript && bun install --frozen-lockfile

build-frontend:
	cd frontend && npm ci && npm run build

unit:
	ctest --test-dir backends/c/build --output-on-failure
	cd backends/rust && cargo test
	cd backends/django && DEBUG=1 .venv/bin/python manage.py test api
	cd backends/typescript && bun test && bunx tsc --noEmit
	cd backends/go && go vet ./... && go test ./...
	cd frontend && npm test

spec-check:
	python3 spec/db/check_parity.py $(PG_URL)/taskly_parity_test

conformance:
	python3 spec/conformance/run.py c rust go django bun bun-express node-express --db $(PG_URL)/taskly_conformance_test

conformance-sqlite:
	python3 spec/conformance/run.py c rust go django bun bun-express node-express --db sqlite

e2e:
	cd frontend && scripts/e2e.sh ../backends/c/build/taskly-api $(PG_URL)/taskly_c_e2e_test
	cd frontend && scripts/e2e.sh ../backends/rust/target/release/taskly-api $(PG_URL)/taskly_rs_e2e_test
	cd frontend && scripts/e2e.sh ../backends/django/bin/taskly-api $(PG_URL)/taskly_dj_e2e_test
	cd frontend && scripts/e2e.sh ../backends/typescript/bin/taskly-api $(PG_URL)/taskly_bun_e2e_test
	cd frontend && scripts/e2e.sh ../backends/go/bin/taskly-api $(PG_URL)/taskly_go_e2e_test

test: unit spec-check conformance conformance-sqlite e2e

up:
	docker compose up --build

clean:
	rm -rf backends/c/build frontend/dist frontend/test-results frontend/playwright-report
	cd backends/rust && cargo clean
