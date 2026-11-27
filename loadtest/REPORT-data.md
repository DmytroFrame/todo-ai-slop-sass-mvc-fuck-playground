# Taskly load test — повні таблиці (згенеровано analyze.py, прогін 2026-11-28)

SLO for capacity: p95 < 500 ms and < 1 % failed/unexpected responses.

## 1. Steps of concurrent users (think time ≈1 s between actions)

| config | users | req/s | p50 ms | p95 ms | p99 ms | failed % | API CPU % | API mem MiB | PG CPU % | SLO |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| c-postgres | 200 | 157 | 3.9 | 24.3 | 57.1 | 0.00 | 10 | 56 | 26 | ✅ |
| c-postgres | 400 | 310 | 2.5 | 19.6 | 217.2 | 0.00 | 11 | 77 | 25 | ✅ |
| c-postgres | 800 | 613 | 1.9 | 47.3 | 177.1 | 0.00 | 13 | 101 | 25 | ✅ |
| c-postgres | 1600 | 790 | 1.8 | 2 352.1 | 20 000.0 | 9.18 | 15 | 112 | 30 | ❌ |
| c-postgres | 3200 | 1 828 | 0.3 | 185.4 | 19 999.9 | 59.67 | 24 | 176 | 30 | ❌ |
| c-postgres | 6400 | 4 034 | 0.2 | 57.9 | 556.2 | 79.59 | 26 | 133 | 38 | ❌ |
| rust-postgres | 200 | 154 | 3.3 | 70.1 | 651.2 | 0.00 | 9 | 49 | 23 | ✅ |
| rust-postgres | 400 | 308 | 2.6 | 93.7 | 885.8 | 1.17 | 16 | 114 | 30 | ❌ |
| rust-postgres | 800 | 597 | 2.2 | 232.2 | 2 148.8 | 0.34 | 22 | 132 | 50 | ✅ |
| rust-postgres | 1600 | 1 106 | 2.1 | 1 105.3 | 4 239.6 | 0.00 | 37 | 240 | 91 | ❌ |
| rust-postgres | 3200 | 1 933 | 3.5 | 2 821.6 | 7 017.0 | 0.00 | 70 | 304 | 158 | ❌ |
| rust-postgres | 6400 | 2 422 | 708.1 | 7 314.0 | 10 014.6 | 3.49 | 76 | 429 | 201 | ❌ |
| django-postgres | 200 | 154 | 5.0 | 104.1 | 179.5 | 0.00 | 35 | 336 | 11 | ✅ |
| django-postgres | 400 | 308 | 3.6 | 186.1 | 270.9 | 0.00 | 43 | 413 | 13 | ✅ |
| django-postgres | 800 | 609 | 3.5 | 435.9 | 563.0 | 0.00 | 79 | 417 | 23 | ✅ |
| django-postgres | 1600 | 1 079 | 34.6 | 891.4 | 1 125.5 | 0.00 | 184 | 422 | 46 | ❌ |
| django-postgres | 3200 | 1 160 | 463.6 | 9 132.8 | 20 000.1 | 5.17 | 198 | 423 | 47 | ❌ |
| django-postgres | 6400 | 1 163 | 541.0 | 20 000.0 | 20 000.1 | 21.90 | 203 | 428 | 41 | ❌ |
| c-sqlite | 200 | 156 | 1.0 | 17.1 | 35.0 | 0.00 | 12 | 57 | – | ✅ |
| c-sqlite | 400 | 311 | 0.8 | 28.5 | 203.9 | 0.00 | 21 | 92 | – | ✅ |
| c-sqlite | 800 | 615 | 0.5 | 49.7 | 136.2 | 0.00 | 27 | 155 | – | ✅ |
| c-sqlite | 1600 | 802 | 0.5 | 2 047.3 | 20 000.0 | 9.04 | 30 | 198 | – | ❌ |
| c-sqlite | 3200 | 1 819 | 0.3 | 292.7 | 20 000.0 | 60.35 | 34 | 211 | – | ❌ |
| c-sqlite | 6400 | 3 974 | 0.3 | 38.6 | 1 012.9 | 79.84 | 42 | 222 | – | ❌ |
| rust-sqlite | 200 | 157 | 1.5 | 31.7 | 50.2 | 0.00 | 19 | 68 | – | ✅ |
| rust-sqlite | 400 | 312 | 1.1 | 61.5 | 103.7 | 0.00 | 27 | 99 | – | ✅ |
| rust-sqlite | 800 | 616 | 0.8 | 153.6 | 409.5 | 0.00 | 36 | 138 | – | ✅ |
| rust-sqlite | 1600 | 1 224 | 0.6 | 320.8 | 800.1 | 0.00 | 59 | 172 | – | ✅ |
| rust-sqlite | 3200 | 2 266 | 1.0 | 936.6 | 1 327.1 | 0.00 | 135 | 267 | – | ❌ |
| rust-sqlite | 6400 | 3 112 | 326.6 | 3 211.0 | 5 839.1 | 0.44 | 203 | 374 | – | ❌ |
| django-sqlite | 200 | 154 | 7.4 | 176.7 | 418.7 | 0.00 | 42 | 374 | – | ✅ |
| django-sqlite | 400 | 304 | 5.3 | 396.1 | 592.9 | 0.00 | 55 | 413 | – | ✅ |
| django-sqlite | 800 | 577 | 7.6 | 684.9 | 1 136.0 | 0.00 | 97 | 419 | – | ❌ |
| django-sqlite | 1600 | 731 | 909.8 | 1 929.1 | 2 893.6 | 0.00 | 121 | 423 | – | ❌ |
| django-sqlite | 3200 | 774 | 1 597.9 | 19 957.9 | 20 000.2 | 8.31 | 123 | 424 | – | ❌ |
| django-sqlite | 6400 | 793 | 1 926.3 | 20 000.1 | 20 001.0 | 33.34 | 139 | 426 | – | ❌ |

## 2. Capacity, peak throughput, password hashing

| config | max users in SLO | req/s there | peak req/s (64 VU, no think) | peak p95 ms | peak API CPU % | logins/s | login p95 ms | cgroup peak MiB (incl. page cache) | OOM | DB size MiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| c-postgres | 800 | 613 | 4 373 | 51.7 | 84 | 134 | 208.3 | 195 | no | 68 |
| rust-postgres | 800 | 597 | 5 373 | 21.5 | 110 | 150 | 247.9 | 433 | no | 72 |
| django-postgres | 800 | 609 | 1 200 | 80.8 | 204 | 92 | 378.6 | 430 | no | 69 |
| c-sqlite | 800 | 615 | 5 972 | 25.5 | 192 | 134 | 230.5 | 1 024 | no | 947 |
| rust-sqlite | 1600 | 1 224 | 4 479 | 29.8 | 222 | 149 | 256.7 | 923 | no | 552 |
| django-sqlite | 400 | 304 | 824 | 149.1 | 124 | 128 | 349.3 | 481 | no | 51 |

## 3. Resource cost

| config | scenario | req/s | API CPU % | API CPU-s / 1000 req | PG CPU-s / 1000 req | API mem MiB | threads/PIDs |
|---|---:|---:|---:|---:|---:|---:|---:|
| c-postgres | s0800 | 613 | 13 | 0.22 | 0.40 | 101 | 1026 |
| c-postgres | max | 4 373 | 84 | 0.19 | 0.45 | 119 | 1025 |
| rust-postgres | s0800 | 597 | 22 | 0.36 | 0.83 | 132 | 8 |
| rust-postgres | max | 5 373 | 110 | 0.20 | 0.34 | 430 | 5 |
| django-postgres | s0800 | 609 | 79 | 1.30 | 0.37 | 417 | 21 |
| django-postgres | max | 1 200 | 204 | 1.70 | 0.36 | 427 | 20 |
| c-sqlite | s0800 | 615 | 27 | 0.43 | – | 155 | 1025 |
| c-sqlite | max | 5 972 | 192 | 0.32 | – | 335 | 1025 |
| rust-sqlite | s0800 | 616 | 36 | 0.58 | – | 138 | 22 |
| rust-sqlite | max | 4 479 | 222 | 0.50 | – | 375 | 19 |
| django-sqlite | s0800 | 577 | 97 | 1.68 | – | 419 | 20 |
| django-sqlite | max | 824 | 124 | 1.50 | – | 426 | 20 |

## 4. Where request time goes, by load (Server-Timing, mean ms per request)

`outside` = k6 duration − server total: accept queue, waiting for a worker/thread, network. `pool` = waiting for a DB connection (C only; Rust counts it inside `db`, Django has none). `hash` includes waiting for a HASH_CONCURRENCY slot. `(sql)` = Rust on PostgreSQL only: statement execution as sqlx reports it, inside `db`.

| config | scenario | server total | db | (sql) | pool | hash | app | outside | queries/req | p95 client |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| c-postgres | s0200 | 5.16 | 3.64 | 0.00 | 1.06 | 0.32 | 0.14 | 5.67 | 4.5 | 24.3 |
| c-postgres | s0400 | 3.55 | 2.40 | 0.00 | 0.88 | 0.19 | 0.07 | 8.14 | 4.5 | 19.6 |
| c-postgres | s0800 | 5.95 | 1.82 | 0.00 | 3.95 | 0.14 | 0.03 | 24.16 | 4.5 | 47.3 |
| c-postgres | s1600 | 2.46 | 1.64 | 0.00 | 0.66 | 0.13 | 0.03 | 155.58 | 4.5 | 2 352.1 |
| c-postgres | s3200 | 6.33 | 1.86 | 0.00 | 4.13 | 0.30 | 0.03 | 174.26 | 4.5 | 185.4 |
| c-postgres | s6400 | 3.22 | 2.35 | 0.00 | 0.70 | 0.12 | 0.05 | 7.92 | 4.5 | 57.9 |
| c-postgres | max | 13.78 | 3.12 | 0.00 | 10.23 | 0.01 | 0.42 | 0.58 | 4.4 | 51.7 |
| c-postgres | login | 117.67 | 5.42 | 0.00 | 58.10 | 53.79 | 0.37 | 1.16 | 3.5 | 208.3 |
| rust-postgres | s0200 | 22.16 | 15.73 | 4.56 | 0.00 | 0.18 | 6.25 | 4.44 | 3.9 | 70.1 |
| rust-postgres | s0400 | 24.63 | 17.56 | 3.31 | 0.00 | 3.23 | 3.83 | 6.54 | 3.9 | 93.7 |
| rust-postgres | s0800 | 66.17 | 44.36 | 3.24 | 0.00 | 0.16 | 21.65 | 14.47 | 3.9 | 232.2 |
| rust-postgres | s1600 | 161.30 | 99.94 | 3.41 | 0.00 | 0.13 | 61.23 | 13.91 | 3.8 | 1 105.3 |
| rust-postgres | s3200 | 427.05 | 300.48 | 4.13 | 0.00 | 0.16 | 126.42 | 16.80 | 3.8 | 2 821.6 |
| rust-postgres | s6400 | 1 463.03 | 1 240.13 | 5.26 | 0.00 | 0.24 | 222.67 | 32.62 | 3.7 | 7 314.0 |
| rust-postgres | max | 11.16 | 10.13 | 1.88 | 0.00 | 0.00 | 1.03 | 0.46 | 4.0 | 21.5 |
| rust-postgres | login | 105.50 | 5.19 | 4.29 | 0.00 | 100.19 | 0.12 | 1.00 | 4.0 | 247.9 |
| django-postgres | s0200 | 5.13 | 2.38 | 0.00 | 0.00 | 0.16 | 2.59 | 10.35 | 3.9 | 104.1 |
| django-postgres | s0400 | 3.90 | 1.94 | 0.00 | 0.00 | 0.13 | 1.83 | 18.38 | 3.9 | 186.1 |
| django-postgres | s0800 | 4.11 | 2.15 | 0.00 | 0.00 | 0.12 | 1.84 | 40.51 | 3.9 | 435.9 |
| django-postgres | s1600 | 8.91 | 5.70 | 0.00 | 0.00 | 0.16 | 3.06 | 203.03 | 3.9 | 891.4 |
| django-postgres | s3200 | 13.76 | 9.01 | 0.00 | 0.00 | 0.24 | 4.51 | 617.81 | 3.9 | 9 132.8 |
| django-postgres | s6400 | 13.70 | 9.01 | 0.00 | 0.00 | 0.32 | 4.37 | 894.60 | 3.7 | 20 000.0 |
| django-postgres | max | 11.74 | 7.80 | 0.00 | 0.00 | 0.00 | 3.93 | 41.42 | 3.9 | 80.8 |
| django-postgres | login | 75.07 | 23.16 | 0.00 | 0.00 | 38.25 | 13.66 | 98.89 | 3.5 | 378.6 |
| c-sqlite | s0200 | 2.23 | 0.74 | 0.00 | 1.15 | 0.25 | 0.09 | 0.60 | 4.5 | 17.1 |
| c-sqlite | s0400 | 2.52 | 0.79 | 0.00 | 1.42 | 0.24 | 0.07 | 11.77 | 4.5 | 28.5 |
| c-sqlite | s0800 | 4.43 | 0.68 | 0.00 | 3.51 | 0.19 | 0.06 | 26.23 | 4.5 | 49.7 |
| c-sqlite | s1600 | 1.61 | 0.74 | 0.00 | 0.65 | 0.19 | 0.04 | 151.07 | 4.5 | 2 047.3 |
| c-sqlite | s3200 | 2.52 | 0.67 | 0.00 | 1.46 | 0.35 | 0.04 | 182.36 | 4.5 | 292.7 |
| c-sqlite | s6400 | 8.36 | 0.90 | 0.00 | 7.22 | 0.17 | 0.07 | 4.23 | 4.5 | 38.6 |
| c-sqlite | max | 9.74 | 2.54 | 0.00 | 7.12 | 0.01 | 0.08 | 0.65 | 4.4 | 25.5 |
| c-sqlite | login | 117.80 | 0.65 | 0.00 | 58.07 | 58.31 | 0.76 | 1.27 | 3.5 | 230.5 |
| rust-sqlite | s0200 | 4.16 | 3.06 | 0.00 | 0.00 | 0.20 | 0.89 | 0.54 | 3.9 | 31.7 |
| rust-sqlite | s0400 | 6.63 | 4.95 | 0.00 | 0.00 | 0.18 | 1.51 | 0.70 | 3.8 | 61.5 |
| rust-sqlite | s0800 | 18.27 | 15.00 | 0.00 | 0.00 | 0.14 | 3.13 | 0.84 | 3.8 | 153.6 |
| rust-sqlite | s1600 | 36.52 | 30.47 | 0.00 | 0.00 | 0.12 | 5.94 | 1.37 | 3.8 | 320.8 |
| rust-sqlite | s3200 | 125.24 | 108.30 | 0.00 | 0.00 | 0.14 | 16.80 | 11.50 | 3.8 | 936.6 |
| rust-sqlite | s6400 | 724.74 | 654.69 | 0.00 | 0.00 | 1.58 | 68.47 | 25.15 | 3.8 | 3 211.0 |
| rust-sqlite | max | 13.78 | 12.19 | 0.00 | 0.00 | 0.00 | 1.59 | 0.33 | 4.0 | 29.8 |
| rust-sqlite | login | 106.53 | 2.22 | 0.00 | 0.00 | 104.17 | 0.14 | 0.51 | 4.0 | 256.7 |
| django-sqlite | s0200 | 10.33 | 6.82 | 0.00 | 0.00 | 0.19 | 3.33 | 19.41 | 4.3 | 176.7 |
| django-sqlite | s0400 | 10.62 | 7.89 | 0.00 | 0.00 | 0.13 | 2.60 | 35.52 | 4.3 | 396.1 |
| django-sqlite | s0800 | 17.42 | 15.57 | 0.00 | 0.00 | 0.12 | 1.72 | 101.82 | 4.3 | 684.9 |
| django-sqlite | s1600 | 22.94 | 21.13 | 0.00 | 0.00 | 0.14 | 1.67 | 1 000.24 | 4.3 | 1 929.1 |
| django-sqlite | s3200 | 23.66 | 21.84 | 0.00 | 0.00 | 0.11 | 1.71 | 1 703.13 | 4.3 | 19 957.9 |
| django-sqlite | s6400 | 23.39 | 21.38 | 0.00 | 0.00 | 0.15 | 1.86 | 2 283.71 | 4.0 | 20 000.1 |
| django-sqlite | max | 12.10 | 10.41 | 0.00 | 0.00 | 0.00 | 1.69 | 65.56 | 4.4 | 149.1 |
| django-sqlite | login | 62.07 | 51.18 | 0.00 | 0.00 | 7.80 | 3.09 | 62.57 | 4.5 | 349.3 |

## 5. Endpoints at s0800 (p95 ms, client side)

| endpoint | c-postgres | rust-postgres | django-postgres | c-sqlite | rust-sqlite | django-sqlite | count (c-postgres) |
|---|---:|---:|---:|---:|---:|---:|---:|
| admin.sessions | 31.0 | 34.7 | 17.0 | 5.2 | 3.9 | 161.2 | 81 |
| admin.user_sessions | 1.2 | 3.9 | 70.3 | 14.7 | 9.4 | 673.0 | 82 |
| admin.users | 126.9 | 1 181.6 | 513.8 | 91.1 | 229.1 | 934.1 | 82 |
| auth.login | 21.8 | 2 277.8 | 19.4 | 31.5 | 21.8 | 144.3 | 92 |
| auth.refresh | 4 843.5 | 3 024.9 | 1 457.8 | 4 898.3 | 204.4 | 1 515.3 | 640 |
| auth.reset_confirm | 18.8 | 15.6 | 20.4 | 27.9 | 22.4 | 130.0 | 40 |
| auth.reset_request | 3.1 | 3.6 | 5.5 | 2.8 | 5.2 | 51.6 | 40 |
| auth.signup | 24.0 | 28.2 | 38.8 | 31.4 | 21.8 | 764.7 | 80 |
| auth.verify | 4.8 | 7.0 | 6.8 | 1.4 | 1.0 | 109.9 | 72 |
| me.get | 181.3 | 2 121.4 | 532.8 | 128.2 | 223.6 | 1 055.3 | 624 |
| me.password | 31.9 | 26.8 | 31.5 | 46.9 | 36.3 | 103.3 | 13 |
| me.patch | 3.5 | 3.8 | 7.0 | 1.5 | 2.6 | 117.1 | 91 |
| me.plan | 3.3 | 5.0 | 6.5 | 14.0 | 2.3 | 111.4 | 107 |
| plans.list | 63.2 | 227.9 | 733.1 | 100.7 | 18.1 | 1 176.9 | 187 |
| script.create | 5.5 | 8.5 | 452.5 | 3.7 | 12.0 | 659.2 | 1 742 |
| script.delete | 5.2 | 7.5 | 10.8 | 2.7 | 4.5 | 570.9 | 1 742 |
| script.list | 66.8 | 2 275.3 | 515.2 | 80.9 | 265.7 | 909.5 | 880 |
| script.update | 5.2 | 7.8 | 22.1 | 3.0 | 5.0 | 560.6 | 880 |
| sessions.list | 1.0 | 2.1 | 4.5 | 2.0 | 2.8 | 112.2 | 214 |
| sessions.logout | 4.2 | 4.0 | 5.7 | 2.3 | 2.6 | 98.7 | 52 |
| todos.create | 3.5 | 4.5 | 24.1 | 2.9 | 4.4 | 651.4 | 3 877 |
| todos.delete | 3.1 | 3.9 | 6.0 | 2.4 | 3.5 | 144.8 | 1 144 |
| todos.filter | 1.6 | 2.2 | 4.9 | 1.6 | 1.6 | 43.6 | 1 125 |
| todos.get | 1.0 | 1.7 | 5.1 | 1.3 | 0.9 | 369.8 | 2 452 |
| todos.list | 105.0 | 113.7 | 502.6 | 64.6 | 496.8 | 661.1 | 2 560 |
| todos.search | 1.8 | 2.3 | 5.2 | 1.6 | 1.9 | 58.1 | 780 |
| todos.toggle | 3.5 | 4.0 | 6.8 | 2.7 | 2.6 | 112.9 | 2 356 |
| todos.update | 3.5 | 4.5 | 7.2 | 2.5 | 3.3 | 155.2 | 2 425 |
| tokens.list | 1.1 | 1.9 | 3.2 | 0.9 | 0.9 | 71.6 | 53 |

### Breakdown per endpoint at s0800 (mean ms: db / pool / hash / app / outside, queries)


**c-postgres**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 3.35 | 32.25 | 0.00 | 0.09 | 736.36 | 4.0 |
| plans.list | 0.00 | 9.37 | 0.00 | 0.01 | 111.07 | 0.0 |
| script.list | 2.64 | 3.87 | 0.00 | 0.04 | 105.09 | 4.0 |
| me.get | 1.50 | 56.37 | 0.00 | 0.02 | 0.86 | 5.0 |
| me.password | 1.35 | 0.00 | 26.50 | 0.03 | 0.30 | 6.0 |
| admin.users | 7.77 | 16.77 | 0.00 | 0.04 | 0.44 | 4.0 |
| admin.sessions | 23.91 | 0.00 | 0.00 | 0.09 | 0.31 | 4.0 |
| auth.signup | 3.89 | 0.00 | 14.68 | 0.09 | 0.29 | 4.0 |
| auth.login | 2.70 | 0.00 | 14.88 | 0.04 | 0.26 | 4.0 |
| auth.reset_confirm | 1.47 | 0.00 | 14.04 | 0.03 | 0.28 | 7.0 |
| todos.list | 1.09 | 13.42 | 0.00 | 0.07 | 0.44 | 4.0 |
| script.create | 3.24 | 0.09 | 0.00 | 0.02 | 0.33 | 7.0 |
| script.update | 3.15 | 0.00 | 0.00 | 0.02 | 0.32 | 4.0 |
| auth.verify | 3.12 | 0.00 | 0.00 | 0.01 | 0.25 | 2.0 |

**rust-postgres**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 32.74 | 0.00 | 0.00 | 870.64 | 372.22 | 2.0 |
| me.get | 938.39 | 0.00 | 0.00 | 0.02 | 3.90 | 3.0 |
| auth.login | 763.13 | 0.00 | 13.37 | 32.31 | 109.55 | 5.0 |
| script.list | 218.17 | 0.00 | 0.00 | 0.05 | 102.78 | 4.0 |
| admin.users | 196.83 | 0.00 | 0.00 | 0.04 | 0.53 | 4.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.02 | 88.14 | 0.0 |
| todos.list | 26.83 | 0.00 | 0.00 | 0.08 | 0.39 | 4.0 |
| admin.sessions | 24.75 | 0.00 | 0.00 | 0.11 | 0.46 | 4.0 |
| me.password | 0.75 | 0.00 | 21.97 | 2.10 | 0.44 | 4.0 |
| auth.signup | 4.47 | 0.00 | 11.35 | 2.38 | 0.44 | 4.0 |
| script.create | 15.27 | 0.00 | 0.00 | 2.18 | 0.39 | 4.8 |
| auth.reset_confirm | 0.66 | 0.00 | 11.39 | 1.37 | 0.28 | 5.0 |
| script.update | 4.71 | 0.00 | 0.00 | 0.01 | 0.37 | 4.0 |
| script.delete | 4.57 | 0.00 | 0.00 | 0.01 | 0.33 | 3.0 |

**django-postgres**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 5.20 | 0.00 | 0.00 | 5.01 | 436.06 | 2.0 |
| me.get | 8.55 | 0.00 | 0.00 | 2.82 | 395.99 | 5.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.04 | 132.01 | 0.0 |
| todos.list | 2.46 | 0.00 | 0.00 | 1.69 | 103.78 | 4.0 |
| admin.users | 7.19 | 0.00 | 0.00 | 1.57 | 81.65 | 4.0 |
| script.list | 2.89 | 0.00 | 0.00 | 1.34 | 58.71 | 4.0 |
| script.create | 3.38 | 0.00 | 0.00 | 2.73 | 39.19 | 4.8 |
| me.password | 0.82 | 0.00 | 23.75 | 2.62 | 0.73 | 4.0 |
| auth.signup | 4.20 | 0.00 | 12.45 | 3.84 | 4.35 | 4.0 |
| auth.reset_confirm | 1.54 | 0.00 | 12.11 | 2.69 | 0.69 | 6.0 |
| auth.login | 3.42 | 0.00 | 11.90 | 0.99 | 0.53 | 4.0 |
| script.update | 3.49 | 0.00 | 0.00 | 1.05 | 11.09 | 4.0 |
| admin.sessions | 10.28 | 0.00 | 0.00 | 1.69 | 0.72 | 4.0 |
| admin.user_sessions | 1.12 | 0.00 | 0.00 | 1.21 | 10.04 | 4.0 |

**c-sqlite**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 4.86 | 42.12 | 0.00 | 0.09 | 851.56 | 4.0 |
| plans.list | 0.00 | 8.78 | 0.00 | 0.02 | 85.65 | 0.0 |
| script.list | 0.77 | 5.89 | 0.00 | 0.06 | 84.48 | 4.0 |
| me.get | 0.29 | 48.48 | 0.00 | 0.08 | 1.21 | 5.0 |
| me.password | 0.12 | 0.00 | 35.67 | 0.04 | 0.37 | 6.0 |
| auth.login | 0.97 | 0.00 | 19.85 | 0.04 | 0.36 | 4.0 |
| auth.signup | 0.84 | 0.00 | 18.75 | 0.10 | 0.49 | 4.0 |
| auth.reset_confirm | 0.93 | 0.00 | 17.47 | 0.03 | 0.47 | 7.0 |
| admin.users | 4.97 | 8.31 | 0.00 | 0.21 | 3.18 | 4.0 |
| todos.list | 0.75 | 8.42 | 0.00 | 0.21 | 0.42 | 4.0 |
| admin.user_sessions | 7.92 | 0.02 | 0.00 | 0.04 | 0.39 | 4.0 |
| admin.sessions | 2.14 | 0.00 | 0.00 | 0.13 | 0.35 | 4.0 |
| me.plan | 1.49 | 0.00 | 0.00 | 0.03 | 0.32 | 6.0 |
| auth.reset_request | 0.82 | 0.00 | 0.00 | 0.09 | 0.46 | 3.0 |

**rust-sqlite**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| me.get | 137.68 | 0.00 | 0.00 | 0.01 | 0.60 | 3.0 |
| auth.refresh | 0.11 | 0.00 | 0.00 | 112.62 | 12.85 | 2.0 |
| todos.list | 87.09 | 0.00 | 0.00 | 0.11 | 0.47 | 4.0 |
| admin.users | 37.50 | 0.00 | 0.00 | 0.05 | 0.27 | 4.0 |
| script.list | 34.50 | 0.00 | 0.00 | 0.06 | 3.16 | 4.0 |
| me.password | 0.35 | 0.00 | 29.81 | 0.10 | 0.28 | 4.0 |
| auth.login | 1.14 | 0.00 | 14.84 | 0.06 | 0.27 | 5.0 |
| auth.reset_confirm | 0.27 | 0.00 | 13.73 | 1.90 | 0.27 | 5.0 |
| auth.signup | 0.89 | 0.00 | 14.01 | 0.10 | 0.34 | 4.0 |
| script.create | 8.18 | 0.00 | 0.00 | 0.79 | 1.04 | 4.8 |
| admin.user_sessions | 5.88 | 0.00 | 0.00 | 0.03 | 0.39 | 4.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.01 | 5.22 | 0.0 |
| admin.sessions | 2.14 | 0.00 | 0.00 | 0.14 | 0.33 | 4.0 |
| auth.reset_request | 1.23 | 0.00 | 0.00 | 0.12 | 0.30 | 3.0 |

**django-sqlite**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| me.get | 1.61 | 0.00 | 0.00 | 2.76 | 776.48 | 5.0 |
| auth.refresh | 26.23 | 0.00 | 0.00 | 2.04 | 718.14 | 3.0 |
| auth.signup | 59.05 | 0.00 | 12.52 | 5.57 | 214.14 | 6.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.04 | 169.04 | 0.0 |
| admin.users | 2.92 | 0.00 | 0.00 | 2.18 | 158.97 | 4.0 |
| todos.list | 0.50 | 0.00 | 0.00 | 2.20 | 157.64 | 4.0 |
| script.list | 22.53 | 0.00 | 0.00 | 1.22 | 113.62 | 4.0 |
| todos.create | 20.95 | 0.00 | 0.00 | 2.38 | 109.85 | 5.8 |
| admin.user_sessions | 0.29 | 0.00 | 0.00 | 1.19 | 110.60 | 4.0 |
| script.create | 30.04 | 0.00 | 0.00 | 2.43 | 76.54 | 5.8 |
| script.update | 41.50 | 0.00 | 0.00 | 1.03 | 65.32 | 4.0 |
| script.delete | 34.12 | 0.00 | 0.00 | 1.88 | 58.82 | 4.0 |
| auth.reset_confirm | 37.35 | 0.00 | 11.58 | 2.63 | 2.09 | 7.0 |
| auth.login | 30.43 | 0.00 | 12.43 | 2.40 | 5.43 | 5.0 |

## PostgreSQL: c-postgres — top statements by total time

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `SELECT s.id, to_char((s.created_at) AT TIME ZONE $4, $5) AS created_at, to_char((s.last_used_at) AT TIME ZONE ` | 836 | 5.7 | 16.1 | 6.816 | 55.4 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 56551 | 5.2 | 14.6 | 0.092 | 46.7 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 330649 | 2.5 | 7.0 | 0.008 | 53.5 | 100.0 |
| `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = $6, completed_at = CASE WHEN ($7)::boolean ` | 69809 | 2.5 | 6.9 | 0.035 | 41.0 | 100.0 |
| `INSERT INTO todos(owner_id, title, notes, priority, due_date, is_done, completed_at) VALUES ($1, $2, $3, $4, (` | 71659 | 2.4 | 6.7 | 0.033 | 39.2 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 47554 | 2.2 | 6.2 | 0.046 | 41.7 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND ($3) AND (title ILIKE $2 OR notes ILIKE $2)` | 56551 | 2.0 | 5.5 | 0.035 | 46.8 | 100.0 |
| `SELECT $3 FROM sessions WHERE id = $1 AND user_id = $2 AND last_used_at > (now() - interval $4)` | 293449 | 1.8 | 5.1 | 0.006 | 44.9 | 100.0 |
| `SELECT count(*) AS n FROM users WHERE email ILIKE $1 OR full_name ILIKE $1` | 424 | 1.8 | 5.1 | 4.248 | 25.5 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $4, ` | 424 | 1.7 | 4.7 | 3.896 | 24.2 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND (NOT is_done) AND (title ILIKE $2 OR notes ILIKE $2)` | 47554 | 1.2 | 3.5 | 0.026 | 43.9 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1` | 75325 | 1.2 | 3.3 | 0.016 | 42.2 | 100.0 |

Active backends by wait event (mean over 390 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 1.75 |
| CPU | running | active | 1.10 |
| IO | WalSync | active | 0.77 |
| CPU | running | idle in transaction | 0.07 |
| Client | ClientRead | active | 0.07 |
| Client | ClientRead | idle in transaction | 0.06 |
| LWLock | WALWrite | idle in transaction | 0.01 |
| Buffer | BufferExclusive | active | 0.01 |
| Timeout | VacuumDelay | active | 0.00 |

## PostgreSQL: rust-postgres — top statements by total time

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `SELECT s.id, s.user_id, (s.last_used_at > (now() - interval $2)) AND u.is_active FROM sessions s JOIN users u ` | 9832 | 209.9 | 55.6 | 21.346 | 112.2 | 100.0 |
| `UPDATE api_tokens SET last_used_at = now() WHERE key_hash = $1 RETURNING user_id` | 50771 | 110.2 | 29.2 | 2.170 | 94.7 | 100.0 |
| `SELECT s.id, to_char((s.created_at) AT TIME ZONE $4, $5) AS created_at, to_char((s.last_used_at) AT TIME ZONE ` | 1794 | 8.6 | 2.3 | 4.813 | 75.5 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 84168 | 6.3 | 1.7 | 0.075 | 59.4 | 100.0 |
| `SELECT count(*) FROM users WHERE email ILIKE $1 OR full_name ILIKE $1` | 927 | 5.0 | 1.3 | 5.433 | 70.5 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $4, ` | 927 | 4.9 | 1.3 | 5.322 | 71.5 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 494399 | 4.3 | 1.1 | 0.009 | 71.3 | 100.0 |
| `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = ($6)::date, completed_at = CASE WHEN ($7)::` | 107486 | 3.9 | 1.0 | 0.036 | 47.6 | 100.0 |
| `INSERT INTO todos(owner_id, title, notes, priority, due_date, is_done, completed_at) VALUES ($1, $2, $3, $4, (` | 107078 | 3.8 | 1.0 | 0.035 | 35.9 | 100.0 |
| `SELECT $3 FROM sessions WHERE id = $1 AND user_id = $2 AND last_used_at > (now() - interval $4)` | 437030 | 3.3 | 0.9 | 0.007 | 34.7 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 60940 | 3.1 | 0.8 | 0.050 | 58.8 | 100.0 |
| `SELECT count(*) FROM todos WHERE owner_id = $1 AND ($3) AND (title ILIKE $2 OR notes ILIKE $2)` | 84172 | 2.7 | 0.7 | 0.033 | 71.2 | 100.0 |

Active backends by wait event (mean over 494 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 2.54 |
| CPU | running | active | 1.76 |
| IO | WalSync | active | 0.84 |
| Client | ClientRead | idle in transaction | 0.39 |
| Client | ClientRead | active | 0.06 |
| CPU | running | idle in transaction | 0.06 |
| IO | WalWrite | active | 0.01 |
| LWLock | WALWrite | idle in transaction | 0.01 |
| LWLock | WALInsert | active | 0.00 |
| IO | WalSync | idle in transaction | 0.00 |

## PostgreSQL: django-postgres — top statements by total time

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `SELECT "sessions"."id", "sessions"."user_id", "sessions"."refresh_token_hash", "sessions"."previous_refresh_to` | 592 | 2.3 | 11.8 | 3.923 | 19.7 | 100.0 |
| `SELECT "users"."id", "users"."email", "users"."password_hash", "users"."full_name", "users"."email_verified", ` | 623 | 2.2 | 10.9 | 3.454 | 8.8 | 100.0 |
| `SELECT COUNT(*) AS "__count" FROM "users" WHERE (UPPER("users"."email"::text) LIKE UPPER($1) OR UPPER("users".` | 623 | 1.6 | 8.0 | 2.518 | 8.0 | 100.0 |
| `INSERT INTO "todos" ("owner_id", "title", "notes", "priority", "due_date", "is_done", "completed_at", "created` | 50253 | 1.5 | 7.5 | 0.029 | 0.8 | 100.0 |
| `UPDATE "todos" SET "title" = $1, "notes" = $2, "priority" = $3, "due_date" = $4::date, "is_done" = $5, "comple` | 48540 | 1.2 | 6.3 | 0.025 | 2.1 | 100.0 |
| `SELECT "users"."id", "users"."email", "users"."password_hash", "users"."full_name", "users"."email_verified", ` | 179979 | 1.2 | 6.1 | 0.007 | 0.4 | 100.0 |
| `SELECT COUNT(*) AS "__count" FROM "todos" WHERE "todos"."owner_id" = $1` | 73552 | 1.1 | 5.5 | 0.015 | 0.6 | 100.0 |
| `SELECT $1 AS "a" FROM "sessions" WHERE ("sessions"."id" = $2 AND "sessions"."last_used_at" > $3::timestamptz A` | 179979 | 1.1 | 5.3 | 0.006 | 1.4 | 100.0 |
| `SELECT "todos"."id", "todos"."owner_id", "todos"."title", "todos"."notes", "todos"."priority", "todos"."due_da` | 28934 | 1.0 | 5.3 | 0.036 | 1.7 | 100.0 |
| `UPDATE "api_tokens" SET "last_used_at" = $1::timestamptz WHERE "api_tokens"."key_hash" = $2` | 35729 | 0.9 | 4.5 | 0.025 | 0.9 | 100.0 |
| `SELECT COUNT(*) AS "__count" FROM "sessions" WHERE "sessions"."last_used_at" > $1::timestamptz` | 593 | 0.7 | 3.5 | 1.154 | 3.6 | 100.0 |
| `SELECT "todos"."id", "todos"."owner_id", "todos"."title", "todos"."notes", "todos"."priority", "todos"."due_da` | 65380 | 0.6 | 3.2 | 0.010 | 2.0 | 100.0 |

Active backends by wait event (mean over 491 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| Client | ClientRead | idle in transaction | 1.78 |
| LWLock | WALWrite | active | 0.63 |
| IO | WalSync | active | 0.59 |
| CPU | running | active | 0.22 |
| Client | ClientRead | active | 0.04 |
| CPU | running | idle in transaction | 0.01 |
| Timeout | VacuumDelay | active | 0.01 |
| LWLock | WALWrite | idle in transaction | 0.01 |

## Unexpected responses (first lines of the k6 log)

- **c-postgres**: 0 auth.refresh ×6455, time="2026-11-28T00:11:16+01:00" level=warning msg="Request Failed" error="unexp ×3525, 0 auth.login ×3406, time="2026-11-28T00:11:39+01:00" level=warning msg="Request Failed" error="unexp ×3067, time="2026-11-28T00:11:42+01:00" level=warning msg="Request Failed" error="unexp ×3032, time="2026-11-28T00:11:36+01:00" level=warning msg="Request Failed" error="unexp ×3030, time="2026-11-28T00:11:19+01:00" level=warning msg="Request Failed" error="unexp ×3021, time="2026-11-28T00:11:48+01:00" level=warning msg="Request Failed" error="unexp ×2979
- **rust-postgres**: 401 todos.delete ×724, 401 todos.toggle ×704, 401 todos.filter ×551, 401 todos.search ×448, 401 todos.update ×232, 0 auth.refresh ×196, 0 todos.delete ×127, 401 sessions.list ×116
- **django-postgres**: 0 auth.refresh ×4153, 0 auth.login ×3119, 0 script.list ×801, 0 script.create ×723, 0 todos.create ×362, 0 todos.list ×349, 401 todos.toggle ×326, 401 todos.delete ×300
- **c-sqlite**: 0 auth.refresh ×7165, time="2026-11-28T00:30:57+01:00" level=warning msg="Request Failed" error="unexp ×4826, 0 auth.login ×3669, time="2026-11-28T00:31:16+01:00" level=warning msg="Request Failed" error="unexp ×3214, time="2026-11-28T00:31:23+01:00" level=warning msg="Request Failed" error="unexp ×2995, time="2026-11-28T00:31:29+01:00" level=warning msg="Request Failed" error="unexp ×2990, time="2026-11-28T00:31:19+01:00" level=warning msg="Request Failed" error="unexp ×2983, time="2026-11-28T00:31:20+01:00" level=warning msg="Request Failed" error="unexp ×2966
- **rust-sqlite**: 0 todos.toggle ×178, 401 todos.delete ×156, 0 auth.refresh ×145, 0 todos.create ×135, 0 todos.update ×106, 0 todos.delete ×97, 0 todos.filter ×95, 0 todos.get ×84
- **django-sqlite**: 0 auth.refresh ×3716, 0 auth.login ×2729, 0 todos.create ×829, 0 script.list ×813, 0 todos.list ×778, 0 script.create ×721, 401 todos.toggle ×450, 401 todos.update ×263
