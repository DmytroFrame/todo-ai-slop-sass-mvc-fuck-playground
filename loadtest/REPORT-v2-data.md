# Taskly load test v2 — повні таблиці (analyze.py, 28.11.2026)

SLO for capacity: p95 < 500 ms and < 1 % failed/unexpected responses.

## 1. Steps of concurrent users (think time ≈1 s between actions)

| config | users | req/s | p50 ms | p95 ms | p99 ms | failed % | API CPU % | API mem MiB | PG CPU % | SLO |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| c-postgres | 200 | 155 | 2.7 | 22.7 | 46.3 | 0.00 | 7 | 55 | 34 | ✅ |
| c-postgres | 400 | 309 | 1.8 | 25.8 | 108.0 | 0.00 | 9 | 76 | 30 | ✅ |
| c-postgres | 800 | 612 | 1.4 | 57.6 | 195.3 | 0.00 | 15 | 102 | 49 | ✅ |
| c-postgres | 1600 | 788 | 1.3 | 2 361.8 | 20 000.0 | 8.83 | 17 | 116 | 51 | ❌ |
| c-postgres | 3200 | 1 824 | 0.5 | 278.8 | 19 999.9 | 60.33 | 39 | 176 | 62 | ❌ |
| c-postgres | 6400 | 3 976 | 0.3 | 33.7 | 1 000.8 | 80.00 | 35 | 133 | 77 | ❌ |
| rust-postgres | 200 | 155 | 3.0 | 22.1 | 1 024.1 | 1.51 | 10 | 104 | 36 | ❌ |
| rust-postgres | 400 | 307 | 2.3 | 91.6 | 972.7 | 0.56 | 14 | 134 | 42 | ✅ |
| rust-postgres | 800 | 595 | 1.9 | 364.0 | 2 138.5 | 0.12 | 21 | 151 | 70 | ✅ |
| rust-postgres | 1600 | 1 077 | 1.8 | 1 728.8 | 5 388.3 | 0.00 | 32 | 183 | 123 | ❌ |
| rust-postgres | 3200 | 1 771 | 3.7 | 5 257.9 | 11 852.4 | 0.16 | 55 | 269 | 196 | ❌ |
| rust-postgres | 6400 | 1 954 | 1 046.2 | 12 613.9 | 13 302.7 | 7.99 | 54 | 375 | 216 | ❌ |
| django-postgres | 200 | 154 | 4.2 | 85.2 | 145.3 | 0.00 | 32 | 372 | 19 | ✅ |
| django-postgres | 400 | 310 | 3.0 | 149.1 | 264.0 | 0.00 | 40 | 413 | 23 | ✅ |
| django-postgres | 800 | 613 | 3.3 | 461.7 | 624.2 | 0.00 | 83 | 417 | 41 | ✅ |
| django-postgres | 1600 | 1 007 | 14.3 | 961.4 | 8 515.1 | 0.10 | 156 | 421 | 62 | ❌ |
| django-postgres | 3200 | 1 170 | 428.7 | 8 262.4 | 20 000.1 | 4.52 | 202 | 422 | 76 | ❌ |
| django-postgres | 6400 | 1 256 | 495.7 | 20 000.0 | 20 000.2 | 17.99 | 203 | 445 | 71 | ❌ |
| bun-postgres | 200 | 157 | 3.0 | 23.5 | 49.0 | 0.00 | 17 | 128 | 28 | ✅ |
| bun-postgres | 400 | 313 | 2.0 | 29.8 | 116.4 | 0.19 | 14 | 160 | 27 | ✅ |
| bun-postgres | 800 | 621 | 1.4 | 23.5 | 212.4 | 0.00 | 21 | 180 | 35 | ✅ |
| bun-postgres | 1600 | 1 241 | 1.3 | 93.7 | 202.3 | 0.00 | 41 | 195 | 61 | ✅ |
| bun-postgres | 3200 | 2 363 | 2.5 | 453.3 | 968.8 | 0.02 | 90 | 307 | 94 | ✅ |
| bun-postgres | 6400 | 3 794 | 7.0 | 1 794.4 | 3 269.1 | 0.00 | 149 | 344 | 140 | ❌ |
| c-cluster | 200 | 155 | 3.3 | 43.3 | 96.7 | 0.00 | 8 | 39 | 35 | ✅ |
| c-cluster | 400 | 313 | 2.1 | 41.5 | 83.1 | 0.00 | 9 | 92 | 31 | ✅ |
| c-cluster | 800 | 611 | 1.5 | 57.2 | 206.3 | 0.00 | 13 | 102 | 43 | ✅ |
| c-cluster | 1600 | 788 | 1.4 | 3 005.3 | 20 000.0 | 8.92 | 16 | 117 | 49 | ❌ |
| c-cluster | 3200 | 1 844 | 0.5 | 219.2 | 20 000.0 | 58.97 | 29 | 176 | 56 | ❌ |
| c-cluster | 6400 | 4 059 | 0.2 | 86.8 | 447.0 | 79.22 | 27 | 132 | 69 | ❌ |
| rust-cluster | 200 | 157 | 3.7 | 83.2 | 371.2 | 0.00 | 9 | 50 | 36 | ✅ |
| rust-cluster | 400 | 306 | 2.4 | 228.3 | 976.3 | 0.00 | 9 | 60 | 38 | ✅ |
| rust-cluster | 800 | 601 | 2.0 | 356.4 | 1 644.7 | 0.24 | 17 | 134 | 62 | ✅ |
| rust-cluster | 1600 | 1 132 | 2.0 | 985.2 | 3 621.7 | 0.03 | 32 | 165 | 114 | ❌ |
| rust-cluster | 3200 | 1 926 | 4.3 | 2 693.9 | 7 226.7 | 0.84 | 78 | 342 | 179 | ❌ |
| rust-cluster | 6400 | 2 503 | 739.1 | 6 365.9 | 8 624.3 | 2.17 | 76 | 414 | 242 | ❌ |
| django-cluster | 200 | 157 | 4.4 | 204.6 | 233.5 | 0.00 | 30 | 279 | 18 | ✅ |
| django-cluster | 400 | 308 | 3.3 | 211.4 | 407.0 | 0.19 | 42 | 414 | 24 | ✅ |
| django-cluster | 800 | 605 | 3.7 | 353.7 | 582.1 | 0.00 | 86 | 418 | 42 | ✅ |
| django-cluster | 1600 | 1 142 | 14.7 | 715.9 | 972.4 | 0.00 | 184 | 422 | 75 | ❌ |
| django-cluster | 3200 | 1 183 | 344.2 | 8 322.1 | 20 000.1 | 4.76 | 197 | 424 | 79 | ❌ |
| django-cluster | 6400 | 1 314 | 347.3 | 20 000.0 | 20 000.7 | 17.05 | 207 | 428 | 77 | ❌ |
| bun-cluster | 200 | 155 | 3.2 | 39.9 | 80.6 | 0.00 | 17 | 126 | 27 | ✅ |
| bun-cluster | 400 | 314 | 2.1 | 27.1 | 57.1 | 0.00 | 15 | 183 | 26 | ✅ |
| bun-cluster | 800 | 623 | 1.5 | 35.9 | 119.1 | 0.02 | 23 | 162 | 36 | ✅ |
| bun-cluster | 1600 | 1 239 | 1.4 | 48.4 | 241.6 | 0.00 | 42 | 186 | 62 | ✅ |
| bun-cluster | 3200 | 2 249 | 2.7 | 648.6 | 1 135.4 | 1.01 | 112 | 273 | 103 | ❌ |
| bun-cluster | 6400 | 3 526 | 74.7 | 2 513.4 | 3 931.3 | 0.21 | 152 | 352 | 137 | ❌ |
| c-sqlite | 200 | 155 | 1.1 | 12.9 | 1 019.0 | 0.00 | 16 | 93 | – | ✅ |
| c-sqlite | 400 | 311 | 0.9 | 24.3 | 217.2 | 0.00 | 26 | 128 | – | ✅ |
| c-sqlite | 800 | 615 | 0.6 | 39.3 | 119.2 | 0.00 | 34 | 160 | – | ✅ |
| c-sqlite | 1600 | 790 | 0.6 | 2 659.7 | 20 000.0 | 9.26 | 36 | 220 | – | ❌ |
| c-sqlite | 3200 | 1 818 | 0.3 | 251.7 | 20 000.0 | 60.38 | 36 | 209 | – | ❌ |
| c-sqlite | 6400 | 3 990 | 0.2 | 30.2 | 991.8 | 80.29 | 38 | 221 | – | ❌ |
| rust-sqlite | 200 | 152 | 1.8 | 17.5 | 1 031.0 | 0.00 | 23 | 84 | – | ✅ |
| rust-sqlite | 400 | 312 | 1.5 | 32.9 | 219.6 | 0.00 | 38 | 117 | – | ✅ |
| rust-sqlite | 800 | 622 | 0.9 | 82.7 | 458.2 | 0.00 | 46 | 139 | – | ✅ |
| rust-sqlite | 1600 | 1 225 | 0.7 | 169.8 | 716.8 | 0.00 | 59 | 169 | – | ✅ |
| rust-sqlite | 3200 | 2 206 | 0.8 | 1 463.3 | 2 091.4 | 0.55 | 128 | 340 | – | ❌ |
| rust-sqlite | 6400 | 3 256 | 204.4 | 3 362.6 | 5 224.7 | 0.13 | 208 | 412 | – | ❌ |
| django-sqlite | 200 | 154 | 6.8 | 196.4 | 292.6 | 0.00 | 41 | 394 | – | ✅ |
| django-sqlite | 400 | 303 | 4.8 | 365.4 | 551.8 | 0.19 | 51 | 416 | – | ✅ |
| django-sqlite | 800 | 587 | 4.0 | 666.0 | 885.4 | 0.00 | 92 | 420 | – | ❌ |
| django-sqlite | 1600 | 860 | 576.0 | 1 604.4 | 2 434.7 | 0.13 | 136 | 425 | – | ❌ |
| django-sqlite | 3200 | 903 | 1 022.8 | 19 966.0 | 20 000.3 | 6.44 | 137 | 426 | – | ❌ |
| django-sqlite | 6400 | 931 | 1 362.7 | 20 000.1 | 20 000.8 | 26.68 | 152 | 430 | – | ❌ |
| bun-sqlite | 200 | 156 | 1.2 | 18.7 | 56.2 | 0.00 | 22 | 134 | – | ✅ |
| bun-sqlite | 400 | 314 | 1.0 | 23.2 | 66.4 | 0.00 | 29 | 147 | – | ✅ |
| bun-sqlite | 800 | 626 | 0.6 | 31.5 | 100.6 | 0.00 | 37 | 178 | – | ✅ |
| bun-sqlite | 1600 | 1 241 | 0.4 | 42.3 | 168.6 | 0.00 | 44 | 206 | – | ✅ |
| bun-sqlite | 3200 | 2 463 | 0.4 | 156.9 | 527.9 | 0.05 | 83 | 235 | – | ✅ |
| bun-sqlite | 6400 | 4 076 | 8.9 | 1 631.5 | 4 821.3 | 0.00 | 146 | 314 | – | ❌ |

## 2. Capacity, peak throughput, password hashing

| config | max users in SLO | req/s there | peak req/s (64 VU, no think) | peak p95 ms | peak API CPU % | logins/s | login p95 ms | cgroup peak MiB (incl. page cache) | OOM | DB size MiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| c-postgres | 800 | 612 | 3 780 | 49.9 | 71 | 128 | 282.1 | 195 | no | 72 |
| rust-postgres | 800 | 595 | 4 585 | 26.2 | 92 | 141 | 262.1 | 379 | no | 79 |
| django-postgres | 800 | 613 | 1 188 | 78.3 | 198 | 106 | 300.3 | 449 | no | 75 |
| bun-postgres | 3200 | 2 363 | 4 929 | 50.9 | 84 | 119 | 325.9 | 365 | no | 80 |
| c-cluster | 800 | 611 | 3 784 | 46.3 | 59 | 124 | 293.4 | 195 | no | 73 |
| rust-cluster | 800 | 601 | 4 047 | 24.4 | 76 | 140 | 267.5 | 419 | no | 77 |
| django-cluster | 800 | 605 | 1 340 | 57.3 | 201 | 105 | 292.1 | 431 | no | 75 |
| bun-cluster | 1600 | 1 239 | 4 827 | 34.7 | 81 | 118 | 382.9 | 400 | no | 80 |
| c-sqlite | 800 | 615 | 6 356 | 24.0 | 191 | 135 | 273.1 | 953 | no | 115 |
| rust-sqlite | 1600 | 1 225 | 4 378 | 31.8 | 220 | 154 | 211.4 | 758 | no | 122 |
| django-sqlite | 400 | 303 | 920 | 148.1 | 135 | 128 | 325.5 | 489 | no | 51 |
| bun-sqlite | 3200 | 2 463 | 9 093 | 16.4 | 126 | 120 | 310.4 | 402 | no | 122 |

## 3. Resource cost

| config | scenario | req/s | API CPU % | API CPU-s / 1000 req | PG CPU-s / 1000 req | API mem MiB | threads/PIDs |
|---|---:|---:|---:|---:|---:|---:|---:|
| c-postgres | s0800 | 612 | 15 | 0.24 | 0.79 | 102 | 1025 |
| c-postgres | max | 3 780 | 71 | 0.19 | 0.58 | 192 | 1025 |
| rust-postgres | s0800 | 595 | 21 | 0.34 | 1.18 | 151 | 9 |
| rust-postgres | max | 4 585 | 92 | 0.20 | 0.48 | 376 | 8 |
| django-postgres | s0800 | 613 | 83 | 1.35 | 0.67 | 417 | 20 |
| django-postgres | max | 1 188 | 198 | 1.67 | 0.62 | 444 | 20 |
| bun-postgres | s0800 | 621 | 21 | 0.34 | 0.56 | 180 | 22 |
| bun-postgres | max | 4 929 | 84 | 0.17 | 0.45 | 187 | 21 |
| c-cluster | s0800 | 611 | 13 | 0.22 | 0.70 | 102 | 1025 |
| c-cluster | max | 3 784 | 59 | 0.15 | 0.58 | 119 | 1025 |
| rust-cluster | s0800 | 601 | 17 | 0.29 | 1.03 | 134 | 8 |
| rust-cluster | max | 4 047 | 76 | 0.19 | 0.50 | 416 | 3 |
| django-cluster | s0800 | 605 | 86 | 1.43 | 0.69 | 418 | 21 |
| django-cluster | max | 1 340 | 201 | 1.50 | 0.61 | 428 | 20 |
| bun-cluster | s0800 | 623 | 23 | 0.37 | 0.57 | 162 | 22 |
| bun-cluster | max | 4 827 | 81 | 0.17 | 0.46 | 192 | 23 |
| c-sqlite | s0800 | 615 | 34 | 0.56 | – | 160 | 1026 |
| c-sqlite | max | 6 356 | 191 | 0.30 | – | 208 | 1025 |
| rust-sqlite | s0800 | 622 | 46 | 0.74 | – | 139 | 22 |
| rust-sqlite | max | 4 378 | 220 | 0.50 | – | 412 | 19 |
| django-sqlite | s0800 | 587 | 92 | 1.57 | – | 420 | 20 |
| django-sqlite | max | 920 | 135 | 1.47 | – | 432 | 20 |
| bun-sqlite | s0800 | 626 | 37 | 0.59 | – | 178 | 23 |
| bun-sqlite | max | 9 093 | 126 | 0.14 | – | 159 | 20 |

## 4. Where request time goes, by load (Server-Timing, mean ms per request)

`outside` = k6 duration − server total: accept queue, waiting for a worker/thread, network. `pool` = waiting for a DB connection (C only; Rust counts it inside `db`, Django has none). `hash` includes waiting for a HASH_CONCURRENCY slot. `(sql)` = Rust on PostgreSQL only: statement execution as sqlx reports it, inside `db`.

| config | scenario | server total | db | (sql) | pool | hash | app | outside | queries/req | p95 client |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| c-postgres | s0200 | 3.83 | 2.50 | 0.00 | 0.92 | 0.27 | 0.13 | 4.73 | 4.4 | 22.7 |
| c-postgres | s0400 | 3.87 | 1.73 | 0.00 | 1.88 | 0.16 | 0.11 | 7.14 | 4.4 | 25.8 |
| c-postgres | s0800 | 6.34 | 1.54 | 0.00 | 4.61 | 0.15 | 0.05 | 25.88 | 4.4 | 57.6 |
| c-postgres | s1600 | 2.27 | 1.27 | 0.00 | 0.79 | 0.15 | 0.05 | 152.75 | 4.4 | 2 361.8 |
| c-postgres | s3200 | 5.50 | 2.21 | 0.00 | 2.71 | 0.50 | 0.08 | 176.20 | 4.4 | 278.8 |
| c-postgres | s6400 | 10.79 | 2.99 | 0.00 | 7.56 | 0.18 | 0.06 | 8.66 | 4.4 | 33.7 |
| c-postgres | max | 16.14 | 3.85 | 0.00 | 11.97 | 0.02 | 0.30 | 0.54 | 4.4 | 49.9 |
| c-postgres | login | 123.48 | 6.37 | 0.00 | 0.00 | 117.06 | 0.05 | 1.28 | 3.5 | 282.1 |
| rust-postgres | s0200 | 6.30 | 5.41 | 3.06 | 0.00 | 0.36 | 0.54 | 16.82 | 4.1 | 22.1 |
| rust-postgres | s0400 | 33.55 | 32.37 | 3.15 | 0.00 | 0.53 | 0.65 | 3.22 | 4.1 | 91.6 |
| rust-postgres | s0800 | 77.60 | 77.05 | 2.92 | 0.00 | 0.14 | 0.42 | 3.61 | 4.1 | 364.0 |
| rust-postgres | s1600 | 210.52 | 206.18 | 3.34 | 0.00 | 0.13 | 4.21 | 8.49 | 4.0 | 1 728.8 |
| rust-postgres | s3200 | 618.30 | 598.78 | 5.20 | 0.00 | 0.16 | 19.36 | 6.19 | 4.0 | 5 257.9 |
| rust-postgres | s6400 | 2 234.62 | 2 184.40 | 6.83 | 0.00 | 0.44 | 49.78 | 15.35 | 3.7 | 12 613.9 |
| rust-postgres | max | 13.40 | 12.79 | 2.42 | 0.00 | 0.00 | 0.61 | 0.35 | 4.1 | 26.2 |
| rust-postgres | login | 110.88 | 13.75 | 11.24 | 0.00 | 96.72 | 0.40 | 2.25 | 4.0 | 262.1 |
| django-postgres | s0200 | 4.47 | 1.91 | 0.00 | 0.00 | 0.19 | 2.38 | 12.79 | 3.9 | 85.2 |
| django-postgres | s0400 | 3.35 | 1.54 | 0.00 | 0.00 | 0.11 | 1.70 | 18.32 | 3.9 | 149.1 |
| django-postgres | s0800 | 3.87 | 1.88 | 0.00 | 0.00 | 0.11 | 1.87 | 40.03 | 3.9 | 461.7 |
| django-postgres | s1600 | 7.42 | 4.57 | 0.00 | 0.00 | 0.16 | 2.69 | 339.16 | 3.9 | 961.4 |
| django-postgres | s3200 | 13.42 | 8.78 | 0.00 | 0.00 | 0.25 | 4.38 | 619.75 | 3.9 | 8 262.4 |
| django-postgres | s6400 | 13.19 | 8.49 | 0.00 | 0.00 | 0.30 | 4.40 | 686.50 | 3.9 | 20 000.0 |
| django-postgres | max | 11.80 | 7.61 | 0.00 | 0.00 | 0.00 | 4.19 | 41.91 | 4.0 | 78.3 |
| django-postgres | login | 64.69 | 21.99 | 0.00 | 0.00 | 29.88 | 12.82 | 86.09 | 3.5 | 300.3 |
| bun-postgres | s0200 | 4.08 | 2.95 | 0.00 | 0.00 | 0.29 | 0.83 | 2.03 | 3.8 | 23.5 |
| bun-postgres | s0400 | 4.72 | 3.81 | 0.00 | 0.00 | 0.35 | 0.55 | 1.85 | 3.8 | 29.8 |
| bun-postgres | s0800 | 2.99 | 2.42 | 0.00 | 0.00 | 0.15 | 0.41 | 11.07 | 3.8 | 23.5 |
| bun-postgres | s1600 | 9.62 | 9.11 | 0.00 | 0.00 | 0.16 | 0.34 | 2.01 | 3.8 | 93.7 |
| bun-postgres | s3200 | 78.68 | 73.58 | 0.00 | 0.00 | 0.23 | 4.87 | 8.33 | 3.8 | 453.3 |
| bun-postgres | s6400 | 400.85 | 371.12 | 0.00 | 0.00 | 1.50 | 28.23 | 17.90 | 3.8 | 1 794.4 |
| bun-postgres | max | 11.84 | 10.12 | 0.00 | 0.00 | 0.00 | 1.72 | 0.90 | 4.0 | 50.9 |
| bun-postgres | login | 135.27 | 7.15 | 0.00 | 0.00 | 128.00 | 0.13 | 1.05 | 4.0 | 325.9 |
| c-cluster | s0200 | 6.61 | 3.52 | 0.00 | 2.71 | 0.29 | 0.09 | 4.14 | 4.4 | 43.3 |
| c-cluster | s0400 | 5.03 | 2.32 | 0.00 | 2.40 | 0.19 | 0.12 | 5.26 | 4.4 | 41.5 |
| c-cluster | s0800 | 5.65 | 1.79 | 0.00 | 3.67 | 0.14 | 0.06 | 26.27 | 4.4 | 57.2 |
| c-cluster | s1600 | 2.80 | 1.70 | 0.00 | 0.91 | 0.14 | 0.05 | 155.48 | 4.4 | 3 005.3 |
| c-cluster | s3200 | 3.28 | 1.79 | 0.00 | 1.04 | 0.41 | 0.05 | 169.82 | 4.5 | 219.2 |
| c-cluster | s6400 | 2.62 | 1.84 | 0.00 | 0.61 | 0.12 | 0.05 | 8.04 | 4.5 | 86.8 |
| c-cluster | max | 16.32 | 4.13 | 0.00 | 12.11 | 0.01 | 0.07 | 0.39 | 4.4 | 46.3 |
| c-cluster | login | 131.37 | 9.91 | 0.00 | 0.00 | 121.37 | 0.09 | 1.74 | 3.4 | 293.4 |
| rust-cluster | s0200 | 17.46 | 16.67 | 3.95 | 0.00 | 0.21 | 0.57 | 1.88 | 4.1 | 83.2 |
| rust-cluster | s0400 | 35.46 | 34.90 | 3.38 | 0.00 | 0.12 | 0.44 | 6.02 | 4.1 | 228.3 |
| rust-cluster | s0800 | 63.11 | 62.37 | 2.95 | 0.00 | 0.15 | 0.59 | 2.69 | 4.1 | 356.4 |
| rust-cluster | s1600 | 136.49 | 135.02 | 2.81 | 0.00 | 0.12 | 1.35 | 11.12 | 4.1 | 985.2 |
| rust-cluster | s3200 | 474.15 | 455.58 | 4.66 | 0.00 | 8.48 | 10.09 | 4.74 | 4.1 | 2 693.9 |
| rust-cluster | s6400 | 1 334.37 | 1 309.10 | 5.07 | 0.00 | 0.20 | 25.07 | 20.90 | 3.9 | 6 365.9 |
| rust-cluster | max | 15.26 | 14.70 | 2.46 | 0.00 | 0.00 | 0.56 | 0.36 | 4.1 | 24.4 |
| rust-cluster | login | 114.21 | 16.04 | 12.60 | 0.00 | 97.62 | 0.56 | 2.57 | 3.9 | 267.5 |
| django-cluster | s0200 | 4.63 | 1.69 | 0.00 | 0.00 | 0.17 | 2.78 | 14.85 | 3.5 | 204.6 |
| django-cluster | s0400 | 3.88 | 1.48 | 0.00 | 0.00 | 0.19 | 2.21 | 23.21 | 3.5 | 211.4 |
| django-cluster | s0800 | 4.43 | 1.80 | 0.00 | 0.00 | 0.11 | 2.51 | 42.06 | 3.5 | 353.7 |
| django-cluster | s1600 | 8.34 | 4.56 | 0.00 | 0.00 | 0.14 | 3.63 | 127.21 | 3.5 | 715.9 |
| django-cluster | s3200 | 13.63 | 7.34 | 0.00 | 0.00 | 0.22 | 6.07 | 597.83 | 3.4 | 8 322.1 |
| django-cluster | s6400 | 12.47 | 7.02 | 0.00 | 0.00 | 0.23 | 5.22 | 635.62 | 3.5 | 20 000.0 |
| django-cluster | max | 10.69 | 6.90 | 0.00 | 0.00 | 0.00 | 3.79 | 36.89 | 4.0 | 57.3 |
| django-cluster | login | 72.94 | 28.56 | 0.00 | 0.00 | 28.05 | 16.32 | 79.69 | 3.5 | 292.1 |
| bun-cluster | s0200 | 6.51 | 5.41 | 0.00 | 0.00 | 0.27 | 0.83 | 1.92 | 3.8 | 39.9 |
| bun-cluster | s0400 | 4.54 | 3.80 | 0.00 | 0.00 | 0.19 | 0.55 | 1.01 | 3.8 | 27.1 |
| bun-cluster | s0800 | 4.69 | 4.09 | 0.00 | 0.00 | 0.16 | 0.44 | 3.06 | 3.8 | 35.9 |
| bun-cluster | s1600 | 7.39 | 6.85 | 0.00 | 0.00 | 0.15 | 0.39 | 3.87 | 3.8 | 48.4 |
| bun-cluster | s3200 | 144.98 | 109.18 | 0.00 | 0.00 | 22.48 | 13.32 | 10.43 | 3.8 | 648.6 |
| bun-cluster | s6400 | 568.31 | 498.35 | 0.00 | 0.00 | 5.69 | 64.27 | 20.94 | 3.8 | 2 513.4 |
| bun-cluster | max | 12.36 | 10.85 | 0.00 | 0.00 | 0.00 | 1.51 | 0.67 | 3.9 | 34.7 |
| bun-cluster | login | 139.44 | 7.19 | 0.00 | 0.00 | 132.10 | 0.16 | 1.05 | 3.9 | 382.9 |
| c-sqlite | s0200 | 1.63 | 0.81 | 0.00 | 0.34 | 0.37 | 0.10 | 29.99 | 4.4 | 12.9 |
| c-sqlite | s0400 | 2.23 | 0.90 | 0.00 | 0.92 | 0.32 | 0.09 | 6.50 | 4.4 | 24.3 |
| c-sqlite | s0800 | 3.77 | 0.79 | 0.00 | 2.65 | 0.23 | 0.10 | 23.96 | 4.4 | 39.3 |
| c-sqlite | s1600 | 1.64 | 0.87 | 0.00 | 0.48 | 0.21 | 0.08 | 154.74 | 4.4 | 2 659.7 |
| c-sqlite | s3200 | 1.85 | 0.76 | 0.00 | 0.56 | 0.46 | 0.07 | 180.48 | 4.4 | 251.7 |
| c-sqlite | s6400 | 3.18 | 0.68 | 0.00 | 2.27 | 0.18 | 0.05 | 6.61 | 4.4 | 30.2 |
| c-sqlite | max | 9.28 | 2.41 | 0.00 | 6.79 | 0.01 | 0.08 | 0.51 | 4.4 | 24.0 |
| c-sqlite | login | 117.13 | 0.77 | 0.00 | 0.00 | 116.32 | 0.04 | 1.70 | 3.5 | 273.1 |
| rust-sqlite | s0200 | 2.66 | 2.18 | 0.00 | 0.00 | 0.32 | 0.15 | 36.94 | 4.1 | 17.5 |
| rust-sqlite | s0400 | 4.01 | 3.64 | 0.00 | 0.00 | 0.24 | 0.13 | 6.13 | 4.1 | 32.9 |
| rust-sqlite | s0800 | 15.25 | 14.98 | 0.00 | 0.00 | 0.18 | 0.09 | 1.13 | 4.1 | 82.7 |
| rust-sqlite | s1600 | 27.86 | 27.67 | 0.00 | 0.00 | 0.11 | 0.07 | 3.25 | 4.1 | 169.8 |
| rust-sqlite | s3200 | 166.80 | 153.11 | 0.00 | 0.00 | 10.67 | 3.02 | 16.15 | 4.1 | 1 463.3 |
| rust-sqlite | s6400 | 631.21 | 621.08 | 0.00 | 0.00 | 1.12 | 9.01 | 9.01 | 4.1 | 3 362.6 |
| rust-sqlite | max | 14.04 | 13.88 | 0.00 | 0.00 | 0.00 | 0.16 | 0.43 | 4.2 | 31.8 |
| rust-sqlite | login | 103.32 | 2.27 | 0.00 | 0.00 | 100.92 | 0.12 | 0.59 | 4.0 | 211.4 |
| django-sqlite | s0200 | 8.04 | 4.15 | 0.00 | 0.00 | 0.19 | 3.71 | 16.36 | 4.3 | 196.4 |
| django-sqlite | s0400 | 7.70 | 4.91 | 0.00 | 0.00 | 0.14 | 2.64 | 32.63 | 4.3 | 365.4 |
| django-sqlite | s0800 | 10.77 | 8.66 | 0.00 | 0.00 | 0.12 | 1.99 | 83.83 | 4.3 | 666.0 |
| django-sqlite | s1600 | 19.19 | 17.30 | 0.00 | 0.00 | 0.16 | 1.74 | 652.61 | 4.3 | 1 604.4 |
| django-sqlite | s3200 | 19.70 | 17.79 | 0.00 | 0.00 | 0.13 | 1.77 | 1 220.87 | 4.3 | 19 966.0 |
| django-sqlite | s6400 | 19.92 | 17.72 | 0.00 | 0.00 | 0.14 | 2.05 | 1 643.36 | 4.0 | 20 000.1 |
| django-sqlite | max | 17.04 | 15.42 | 0.00 | 0.00 | 0.00 | 1.62 | 52.48 | 4.4 | 148.1 |
| django-sqlite | login | 64.99 | 52.84 | 0.00 | 0.00 | 8.88 | 3.27 | 65.63 | 4.4 | 325.5 |
| bun-sqlite | s0200 | 1.26 | 0.36 | 0.00 | 0.00 | 0.45 | 0.44 | 7.38 | 3.8 | 18.7 |
| bun-sqlite | s0400 | 0.96 | 0.31 | 0.00 | 0.00 | 0.31 | 0.34 | 4.40 | 3.8 | 23.2 |
| bun-sqlite | s0800 | 0.69 | 0.21 | 0.00 | 0.00 | 0.23 | 0.26 | 5.74 | 3.8 | 31.5 |
| bun-sqlite | s1600 | 0.49 | 0.13 | 0.00 | 0.00 | 0.16 | 0.20 | 8.38 | 3.8 | 42.3 |
| bun-sqlite | s3200 | 5.36 | 0.29 | 0.00 | 0.00 | 0.24 | 4.83 | 24.34 | 3.8 | 156.9 |
| bun-sqlite | s6400 | 159.04 | 1.39 | 0.00 | 0.00 | 1.89 | 155.77 | 94.51 | 3.8 | 1 631.5 |
| bun-sqlite | max | 0.20 | 0.12 | 0.00 | 0.00 | 0.00 | 0.08 | 6.61 | 3.9 | 16.4 |
| bun-sqlite | login | 132.99 | 0.29 | 0.00 | 0.00 | 132.61 | 0.09 | 0.99 | 4.0 | 310.4 |

## 5. Endpoints at s0800 (p95 ms, client side)

| endpoint | c-postgres | rust-postgres | django-postgres | bun-postgres | c-cluster | rust-cluster | django-cluster | bun-cluster | c-sqlite | rust-sqlite | django-sqlite | bun-sqlite | count (c-postgres) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| admin.sessions | 34.4 | 34.0 | 17.1 | 29.1 | 27.2 | 27.7 | 18.0 | 26.1 | 9.0 | 8.7 | 130.6 | 7.8 | 80 |
| admin.user_sessions | 1.3 | 2.8 | 5.2 | 3.5 | 1.3 | 2.8 | 163.5 | 3.5 | 22.1 | 16.6 | 568.4 | 19.8 | 83 |
| admin.users | 86.6 | 1 707.6 | 557.6 | 54.0 | 91.1 | 1 561.0 | 511.7 | 81.9 | 67.1 | 148.6 | 725.4 | 83.6 | 83 |
| auth.login | 22.4 | 2 354.0 | 19.0 | 24.6 | 20.4 | 1 909.9 | 22.3 | 29.8 | 42.3 | 33.6 | 101.8 | 48.0 | 106 |
| auth.refresh | 5 377.9 | 2 142.3 | 506.0 | 1 023.4 | 4 657.7 | 1 582.1 | 1 586.5 | 230.7 | 4 655.0 | 148.2 | 1 975.4 | 211.2 | 640 |
| auth.reset_confirm | 18.6 | 15.8 | 19.4 | 20.0 | 17.8 | 15.2 | 21.9 | 23.0 | 31.7 | 31.5 | 70.3 | 41.0 | 40 |
| auth.reset_request | 3.0 | 2.8 | 5.8 | 3.5 | 3.7 | 3.5 | 6.6 | 3.7 | 1.5 | 3.2 | 23.1 | 4.0 | 43 |
| auth.signup | 28.3 | 22.5 | 44.1 | 26.6 | 25.8 | 23.3 | 169.7 | 40.3 | 37.3 | 33.9 | 627.8 | 46.3 | 80 |
| auth.verify | 7.3 | 7.0 | 6.5 | 7.1 | 6.2 | 6.4 | 7.3 | 7.3 | 1.5 | 2.5 | 26.3 | 2.1 | 75 |
| me.get | 179.5 | 2 232.6 | 594.5 | 61.3 | 120.0 | 1 718.3 | 543.6 | 86.2 | 102.6 | 221.2 | 814.4 | 117.0 | 624 |
| me.password | 40.4 | 28.1 | 27.5 | 34.8 | 36.8 | 81.0 | 30.7 | 34.4 | 58.8 | 38.1 | 161.9 | 64.9 | 8 |
| me.patch | 3.9 | 3.7 | 7.7 | 4.4 | 3.8 | 5.0 | 7.4 | 3.6 | 4.0 | 4.4 | 37.2 | 2.1 | 73 |
| me.plan | 3.8 | 4.2 | 6.2 | 3.6 | 4.1 | 4.3 | 6.9 | 4.2 | 1.6 | 2.8 | 25.5 | 2.2 | 108 |
| plans.list | 244.8 | 27.4 | 357.3 | 209.4 | 411.3 | 37.3 | 407.1 | 209.5 | 16.3 | 17.3 | 745.9 | 97.6 | 188 |
| script.create | 4.4 | 6.0 | 488.2 | 4.4 | 4.0 | 6.9 | 347.1 | 4.0 | 4.4 | 13.2 | 714.3 | 5.8 | 1 748 |
| script.delete | 3.6 | 5.5 | 7.7 | 3.6 | 3.3 | 5.6 | 84.5 | 3.3 | 4.0 | 4.4 | 276.1 | 3.8 | 1 748 |
| script.list | 93.1 | 2 378.0 | 361.9 | 102.5 | 152.1 | 1 856.4 | 346.4 | 138.1 | 107.8 | 206.7 | 683.2 | 89.3 | 883 |
| script.update | 3.5 | 5.7 | 8.6 | 3.7 | 3.9 | 6.3 | 180.3 | 3.6 | 4.2 | 4.9 | 509.1 | 4.7 | 883 |
| sessions.list | 1.2 | 1.6 | 5.4 | 1.0 | 1.1 | 2.2 | 5.3 | 1.2 | 2.4 | 4.2 | 62.6 | 3.6 | 215 |
| sessions.logout | 2.8 | 3.5 | 6.0 | 4.3 | 3.8 | 6.7 | 6.1 | 3.5 | 2.5 | 9.0 | 68.3 | 2.4 | 66 |
| todos.clear | 0.0 | 0.0 | 0.0 | 1.6 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0.0 | 0 |
| todos.create | 3.9 | 3.9 | 13.2 | 4.3 | 3.9 | 4.3 | 142.7 | 4.2 | 5.6 | 5.4 | 559.0 | 5.0 | 3 855 |
| todos.delete | 3.6 | 3.6 | 6.6 | 3.4 | 3.4 | 4.8 | 7.3 | 3.6 | 2.3 | 3.7 | 40.0 | 3.2 | 1 169 |
| todos.filter | 1.6 | 1.8 | 5.5 | 1.0 | 1.5 | 2.0 | 6.1 | 1.2 | 2.1 | 2.8 | 5.2 | 2.1 | 1 153 |
| todos.get | 1.0 | 1.7 | 5.2 | 0.9 | 0.9 | 1.5 | 6.0 | 1.0 | 1.5 | 1.4 | 112.1 | 3.0 | 2 414 |
| todos.list | 108.5 | 148.1 | 634.3 | 16.9 | 62.9 | 145.3 | 580.1 | 43.0 | 40.8 | 472.0 | 850.8 | 27.0 | 2 526 |
| todos.search | 1.7 | 1.9 | 5.4 | 1.1 | 1.6 | 2.1 | 6.1 | 1.2 | 2.0 | 2.9 | 5.9 | 3.1 | 785 |
| todos.toggle | 4.1 | 4.7 | 7.4 | 3.6 | 3.8 | 4.1 | 8.3 | 3.6 | 3.0 | 4.0 | 50.4 | 3.8 | 2 343 |
| todos.update | 4.0 | 4.9 | 8.3 | 3.5 | 3.7 | 4.0 | 8.2 | 3.6 | 3.3 | 4.4 | 80.2 | 3.9 | 2 399 |
| tokens.list | 1.4 | 1.6 | 3.5 | 0.9 | 1.2 | 2.1 | 3.7 | 1.1 | 1.6 | 1.5 | 4.0 | 1.5 | 67 |

### Breakdown per endpoint at s0800 (mean ms: db / pool / hash / app / outside, queries)


**c-postgres**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 3.41 | 44.17 | 0.00 | 0.59 | 788.36 | 1.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.01 | 135.50 | 0.0 |
| script.list | 1.15 | 6.45 | 0.00 | 0.05 | 108.77 | 4.1 |
| me.get | 1.66 | 63.68 | 0.00 | 0.03 | 0.75 | 5.0 |
| me.password | 1.56 | 0.00 | 28.85 | 0.04 | 0.29 | 6.0 |
| admin.sessions | 26.35 | 0.00 | 0.00 | 0.10 | 0.36 | 4.0 |
| auth.signup | 5.41 | 0.00 | 15.02 | 0.12 | 0.29 | 4.0 |
| admin.users | 7.61 | 10.94 | 0.00 | 0.05 | 0.41 | 4.0 |
| auth.login | 3.41 | 0.00 | 14.65 | 0.05 | 0.26 | 4.0 |
| todos.list | 1.40 | 14.67 | 0.00 | 0.07 | 0.53 | 4.0 |
| auth.reset_confirm | 1.54 | 0.00 | 14.20 | 0.03 | 0.23 | 7.0 |
| auth.verify | 3.72 | 0.00 | 0.00 | 0.02 | 0.31 | 2.0 |
| script.create | 1.91 | 0.37 | 0.00 | 0.02 | 0.31 | 7.0 |
| todos.toggle | 1.71 | 0.03 | 0.00 | 0.03 | 0.31 | 4.0 |

**rust-postgres**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| me.get | 1 261.38 | 0.00 | 0.00 | 0.02 | 3.44 | 3.0 |
| auth.refresh | 930.23 | 0.00 | 0.00 | 0.03 | 98.59 | 1.0 |
| auth.login | 532.54 | 0.00 | 12.87 | 15.89 | 8.66 | 5.0 |
| script.list | 322.49 | 0.00 | 0.00 | 0.05 | 14.49 | 4.1 |
| admin.users | 263.43 | 0.00 | 0.00 | 0.05 | 0.40 | 4.0 |
| todos.list | 35.43 | 0.00 | 0.00 | 0.07 | 0.34 | 4.0 |
| admin.sessions | 25.81 | 0.00 | 0.00 | 0.11 | 0.34 | 4.0 |
| me.password | 0.62 | 0.00 | 22.62 | 1.43 | 0.26 | 5.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.01 | 20.02 | 0.0 |
| auth.signup | 4.71 | 0.00 | 11.61 | 2.03 | 0.32 | 4.0 |
| auth.reset_confirm | 0.61 | 0.00 | 11.33 | 1.35 | 0.33 | 6.0 |
| script.create | 3.00 | 0.00 | 0.00 | 1.38 | 0.30 | 5.8 |
| auth.verify | 3.73 | 0.00 | 0.00 | 0.06 | 0.25 | 2.0 |
| script.update | 3.07 | 0.00 | 0.00 | 0.01 | 0.28 | 4.0 |

**django-postgres**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| me.get | 8.27 | 0.00 | 0.00 | 2.70 | 491.28 | 5.0 |
| auth.refresh | 4.39 | 0.00 | 0.00 | 2.16 | 265.22 | 2.0 |
| todos.list | 2.49 | 0.00 | 0.00 | 1.65 | 137.82 | 4.0 |
| admin.users | 7.13 | 0.00 | 0.00 | 1.66 | 98.22 | 4.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.04 | 57.09 | 0.0 |
| script.create | 1.96 | 0.00 | 0.00 | 2.93 | 43.31 | 4.8 |
| script.list | 2.09 | 0.00 | 0.00 | 1.46 | 36.82 | 4.1 |
| me.password | 0.47 | 0.00 | 21.87 | 2.83 | 0.47 | 4.0 |
| auth.signup | 5.60 | 0.00 | 11.89 | 4.04 | 2.50 | 4.0 |
| auth.login | 3.38 | 0.00 | 11.56 | 1.05 | 0.57 | 4.0 |
| auth.reset_confirm | 1.49 | 0.00 | 11.45 | 2.55 | 0.64 | 6.0 |
| admin.sessions | 11.63 | 0.00 | 0.00 | 1.77 | 0.73 | 4.0 |
| script.update | 2.18 | 0.00 | 0.00 | 1.11 | 8.42 | 4.0 |
| todos.create | 1.33 | 0.00 | 0.00 | 3.27 | 2.44 | 4.8 |

**bun-postgres**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 19.42 | 0.00 | 0.00 | 0.03 | 357.46 | 1.0 |
| script.list | 6.64 | 0.00 | 0.00 | 0.04 | 35.83 | 4.1 |
| me.password | 0.66 | 0.00 | 30.20 | 1.27 | 0.27 | 4.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.02 | 28.45 | 0.0 |
| me.get | 24.80 | 0.00 | 0.00 | 0.07 | 1.73 | 3.0 |
| admin.sessions | 24.88 | 0.00 | 0.00 | 0.08 | 0.27 | 4.0 |
| auth.signup | 5.17 | 0.00 | 15.97 | 0.35 | 0.30 | 4.0 |
| auth.login | 3.24 | 0.00 | 16.22 | 0.11 | 0.23 | 5.0 |
| auth.reset_confirm | 0.45 | 0.00 | 15.61 | 1.36 | 0.22 | 5.0 |
| admin.users | 12.85 | 0.00 | 0.00 | 0.07 | 0.27 | 4.0 |
| auth.verify | 3.99 | 0.00 | 0.00 | 0.09 | 0.24 | 2.0 |
| todos.list | 2.11 | 0.00 | 0.00 | 0.06 | 1.05 | 4.0 |
| script.create | 0.33 | 0.00 | 0.00 | 1.67 | 0.27 | 4.8 |
| auth.reset_request | 1.66 | 0.00 | 0.00 | 0.29 | 0.25 | 3.0 |

**c-cluster**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 3.68 | 38.51 | 0.00 | 0.99 | 785.73 | 1.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.01 | 147.79 | 0.0 |
| script.list | 1.40 | 5.24 | 0.00 | 0.05 | 121.80 | 4.1 |
| me.get | 3.23 | 50.88 | 0.00 | 0.04 | 0.34 | 5.0 |
| me.password | 1.89 | 0.00 | 28.53 | 0.04 | 0.25 | 6.0 |
| admin.sessions | 24.12 | 0.00 | 0.00 | 0.10 | 0.31 | 4.0 |
| auth.signup | 5.20 | 0.13 | 13.97 | 0.11 | 0.63 | 4.0 |
| admin.users | 7.77 | 11.60 | 0.00 | 0.06 | 0.24 | 4.0 |
| auth.login | 3.36 | 0.00 | 13.64 | 0.04 | 0.26 | 4.0 |
| auth.reset_confirm | 1.93 | 0.00 | 13.65 | 0.03 | 0.21 | 7.0 |
| todos.list | 1.26 | 7.72 | 0.00 | 0.08 | 0.29 | 4.0 |
| me.patch | 3.83 | 0.00 | 0.00 | 0.02 | 0.22 | 6.0 |
| auth.verify | 3.56 | 0.13 | 0.00 | 0.02 | 0.25 | 2.0 |
| me.plan | 2.16 | 1.25 | 0.00 | 0.02 | 0.20 | 6.0 |

**rust-cluster**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| me.get | 913.84 | 0.00 | 0.00 | 0.02 | 0.45 | 3.0 |
| auth.refresh | 767.42 | 0.00 | 0.00 | 0.01 | 77.07 | 1.0 |
| auth.login | 641.68 | 0.00 | 13.40 | 18.45 | 30.23 | 5.0 |
| script.list | 252.69 | 0.00 | 0.00 | 0.04 | 8.25 | 4.1 |
| admin.users | 247.19 | 0.00 | 0.00 | 0.04 | 0.29 | 4.0 |
| me.password | 9.23 | 0.00 | 24.44 | 0.92 | 0.32 | 5.0 |
| todos.list | 33.84 | 0.00 | 0.00 | 0.06 | 0.26 | 4.0 |
| admin.sessions | 24.59 | 0.00 | 0.00 | 0.10 | 0.27 | 4.0 |
| auth.signup | 5.68 | 0.00 | 11.48 | 0.33 | 0.28 | 4.0 |
| auth.reset_confirm | 0.87 | 0.00 | 11.07 | 1.31 | 0.22 | 6.0 |
| sessions.logout | 11.42 | 0.00 | 0.00 | 0.01 | 0.25 | 3.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.01 | 11.66 | 0.0 |
| me.patch | 8.25 | 0.00 | 0.00 | 0.02 | 0.26 | 4.0 |
| sessions.list | 7.43 | 0.00 | 0.00 | 0.75 | 0.23 | 4.0 |

**django-cluster**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 5.12 | 0.00 | 0.00 | 2.32 | 424.07 | 2.0 |
| me.get | 2.81 | 0.00 | 0.00 | 8.17 | 389.90 | 2.0 |
| todos.list | 1.10 | 0.00 | 0.00 | 3.35 | 105.26 | 2.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.04 | 108.95 | 0.0 |
| admin.users | 1.15 | 0.00 | 0.00 | 8.93 | 79.33 | 2.0 |
| script.list | 1.37 | 0.00 | 0.00 | 3.00 | 50.65 | 2.1 |
| script.create | 2.14 | 0.00 | 0.00 | 3.46 | 35.85 | 4.8 |
| auth.signup | 6.19 | 0.00 | 11.83 | 5.73 | 16.33 | 4.0 |
| me.password | 1.45 | 0.00 | 22.55 | 2.25 | 0.54 | 4.0 |
| script.update | 3.66 | 0.00 | 0.00 | 1.19 | 17.75 | 4.0 |
| todos.create | 1.78 | 0.00 | 0.00 | 3.80 | 15.80 | 4.8 |
| admin.user_sessions | 0.69 | 0.00 | 0.00 | 2.41 | 17.50 | 2.0 |
| auth.login | 4.20 | 0.00 | 11.72 | 1.18 | 0.54 | 4.0 |
| auth.reset_confirm | 1.86 | 0.00 | 11.73 | 2.98 | 0.51 | 6.0 |

**bun-cluster**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 40.34 | 0.00 | 0.00 | 0.04 | 77.80 | 1.0 |
| me.get | 36.02 | 0.00 | 0.00 | 0.09 | 1.34 | 3.0 |
| me.password | 0.52 | 0.00 | 30.31 | 1.52 | 0.20 | 4.0 |
| script.list | 11.55 | 0.00 | 0.00 | 0.05 | 17.03 | 4.1 |
| auth.login | 7.72 | 0.00 | 16.48 | 0.12 | 0.46 | 5.0 |
| auth.signup | 6.86 | 0.00 | 16.12 | 0.36 | 0.29 | 4.0 |
| admin.sessions | 22.81 | 0.00 | 0.00 | 0.08 | 0.26 | 4.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.02 | 22.65 | 0.0 |
| auth.reset_confirm | 0.66 | 0.00 | 15.98 | 1.52 | 0.24 | 5.0 |
| admin.users | 17.10 | 0.00 | 0.00 | 0.09 | 0.47 | 4.0 |
| todos.list | 6.92 | 0.00 | 0.00 | 0.06 | 0.64 | 4.0 |
| auth.verify | 3.90 | 0.00 | 0.00 | 0.08 | 0.25 | 2.0 |
| todos.create | 0.63 | 0.00 | 0.00 | 1.79 | 0.24 | 4.8 |
| me.patch | 2.12 | 0.00 | 0.00 | 0.09 | 0.26 | 4.0 |

**c-sqlite**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 3.36 | 35.11 | 0.00 | 1.91 | 730.65 | 1.0 |
| script.list | 1.07 | 3.87 | 0.00 | 0.09 | 104.55 | 4.1 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.02 | 94.13 | 0.0 |
| me.password | 0.20 | 0.00 | 46.40 | 0.06 | 0.47 | 6.0 |
| me.get | 0.26 | 40.12 | 0.00 | 0.04 | 0.86 | 5.0 |
| auth.login | 0.90 | 0.00 | 25.08 | 0.05 | 0.37 | 4.0 |
| auth.signup | 0.38 | 0.00 | 22.55 | 0.11 | 0.48 | 4.0 |
| auth.reset_confirm | 1.74 | 0.00 | 18.46 | 0.03 | 0.28 | 7.0 |
| admin.users | 4.79 | 7.09 | 0.00 | 0.08 | 0.36 | 4.0 |
| admin.user_sessions | 11.67 | 0.00 | 0.00 | 0.06 | 0.52 | 4.0 |
| todos.list | 0.63 | 5.29 | 0.00 | 0.11 | 0.46 | 4.0 |
| admin.sessions | 3.07 | 0.00 | 0.00 | 0.16 | 0.41 | 4.0 |
| todos.create | 0.99 | 0.02 | 0.00 | 0.05 | 0.87 | 7.0 |
| script.delete | 0.75 | 0.01 | 0.00 | 0.02 | 0.79 | 3.0 |

**rust-sqlite**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| me.get | 101.81 | 0.00 | 0.00 | 0.02 | 1.81 | 3.0 |
| todos.list | 84.98 | 0.00 | 0.00 | 0.11 | 0.41 | 4.0 |
| auth.refresh | 46.38 | 0.00 | 0.00 | 0.01 | 22.37 | 1.0 |
| admin.users | 38.69 | 0.00 | 0.00 | 0.07 | 0.43 | 4.0 |
| me.password | 0.50 | 0.00 | 31.32 | 0.06 | 0.28 | 5.0 |
| script.list | 26.92 | 0.00 | 0.00 | 0.08 | 3.21 | 4.1 |
| auth.login | 1.75 | 0.00 | 18.76 | 0.08 | 0.31 | 5.0 |
| auth.reset_confirm | 3.02 | 0.00 | 15.63 | 0.14 | 0.26 | 6.0 |
| auth.signup | 0.91 | 0.00 | 17.24 | 0.11 | 0.33 | 4.0 |
| script.create | 7.47 | 0.00 | 0.00 | 0.24 | 0.72 | 5.8 |
| admin.user_sessions | 7.64 | 0.00 | 0.00 | 0.04 | 0.33 | 4.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.02 | 6.11 | 0.0 |
| admin.sessions | 3.06 | 0.00 | 0.00 | 0.22 | 0.39 | 4.0 |
| sessions.logout | 2.15 | 0.00 | 0.00 | 0.03 | 0.36 | 3.0 |

**django-sqlite**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 19.86 | 0.00 | 0.00 | 1.13 | 736.20 | 2.0 |
| me.get | 3.09 | 0.00 | 0.00 | 5.77 | 641.07 | 5.0 |
| todos.list | 0.66 | 0.00 | 0.00 | 2.97 | 179.04 | 4.0 |
| auth.signup | 31.03 | 0.00 | 12.07 | 6.44 | 112.45 | 6.0 |
| admin.users | 3.56 | 0.00 | 0.00 | 3.17 | 123.06 | 4.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.04 | 128.06 | 0.0 |
| script.list | 3.47 | 0.00 | 0.00 | 1.41 | 102.29 | 4.1 |
| script.create | 12.95 | 0.00 | 0.00 | 2.99 | 77.53 | 5.8 |
| todos.create | 14.84 | 0.00 | 0.00 | 2.48 | 63.31 | 5.8 |
| admin.user_sessions | 0.29 | 0.00 | 0.00 | 1.39 | 78.56 | 4.0 |
| script.update | 11.73 | 0.00 | 0.00 | 1.14 | 52.55 | 4.0 |
| me.password | 26.52 | 0.00 | 22.25 | 2.52 | 0.77 | 5.0 |
| script.delete | 12.63 | 0.00 | 0.00 | 2.22 | 29.78 | 4.0 |
| auth.login | 22.69 | 0.00 | 11.63 | 2.29 | 1.21 | 5.0 |

**bun-sqlite**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 0.35 | 0.00 | 0.00 | 0.04 | 88.87 | 1.0 |
| me.get | 0.01 | 0.00 | 0.00 | 0.01 | 60.24 | 3.0 |
| me.password | 0.05 | 0.00 | 43.18 | 0.91 | 1.44 | 4.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.04 | 29.15 | 0.0 |
| auth.login | 0.29 | 0.00 | 23.70 | 1.05 | 1.44 | 5.0 |
| auth.signup | 0.75 | 0.00 | 22.73 | 0.38 | 0.63 | 4.0 |
| auth.reset_confirm | 0.10 | 0.00 | 20.66 | 1.15 | 0.65 | 5.0 |
| admin.users | 2.81 | 0.00 | 0.00 | 0.35 | 11.72 | 4.0 |
| script.list | 0.21 | 0.00 | 0.00 | 0.25 | 12.48 | 4.1 |
| admin.user_sessions | 8.75 | 0.00 | 0.00 | 0.28 | 0.62 | 4.0 |
| todos.list | 0.20 | 0.00 | 0.00 | 0.23 | 5.66 | 4.0 |
| admin.sessions | 2.48 | 0.00 | 0.00 | 0.31 | 0.85 | 4.0 |
| auth.reset_request | 0.12 | 0.00 | 0.00 | 0.64 | 1.22 | 3.0 |
| script.create | 0.09 | 0.00 | 0.00 | 0.55 | 0.95 | 4.8 |

## PostgreSQL: c-postgres — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 1370118 | 41.3 | 55.1 | 186 |
| db-replica-1 | 783 | 0.0 | 0.0 | 10 |
| db-replica-2 | 783 | 0.0 | 0.0 | 11 |
| db-replica-3 | 783 | 0.0 | 0.0 | 11 |

## PostgreSQL: c-postgres — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 51226 | 5.8 | 14.1 | 0.114 | 72.4 | 100.0 |
| `SELECT s.id, to_char((s.created_at) AT TIME ZONE $4, $5) AS created_at, to_char((s.last_used_at) AT TIME ZONE ` | 861 | 5.1 | 12.3 | 5.887 | 51.8 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND (NOT is_done) AND (title ILIKE $2 OR notes ILIKE $2)` | 41858 | 3.7 | 8.9 | 0.088 | 43.4 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND ($3) AND (title ILIKE $2 OR notes ILIKE $2)` | 51226 | 3.6 | 8.8 | 0.071 | 41.9 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 41858 | 3.3 | 7.9 | 0.078 | 76.0 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1` | 69357 | 3.1 | 7.6 | 0.045 | 38.5 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 301758 | 2.3 | 5.6 | 0.008 | 77.2 | 100.0 |
| `INSERT INTO todos(owner_id, title, notes, priority, due_date, is_done, completed_at) VALUES ($1, $2, $3, $4, (` | 65708 | 2.1 | 5.1 | 0.032 | 32.9 | 100.0 |
| `SELECT count(*) AS n FROM users WHERE email ILIKE $1 OR full_name ILIKE $1` | 435 | 2.1 | 5.0 | 4.748 | 81.6 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $4, ` | 435 | 2.0 | 4.7 | 4.496 | 74.7 | 100.0 |
| `SELECT $3 FROM sessions WHERE id = $1 AND user_id = $2 AND last_used_at > (now() - interval $4)` | 266798 | 1.8 | 4.3 | 0.007 | 42.8 | 100.0 |
| `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = $6, completed_at = CASE WHEN ($7)::boolean ` | 64178 | 1.7 | 4.0 | 0.026 | 9.3 | 100.0 |

Active backends on db by wait event (mean over 370 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 2.35 |
| CPU | running | active | 1.17 |
| IO | WalSync | active | 0.73 |
| CPU | running | idle in transaction | 0.07 |
| Client | ClientRead | idle in transaction | 0.06 |
| IO | WalWrite | active | 0.02 |
| Client | ClientRead | active | 0.01 |
| LWLock | WALInsert | active | 0.00 |

## PostgreSQL: rust-postgres — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 1910423 | 511.5 | 84.9 | 185 |
| db-replica-1 | 781 | 0.0 | 0.0 | 12 |
| db-replica-2 | 782 | 0.1 | 0.0 | 12 |
| db-replica-3 | 782 | 0.0 | 0.0 | 12 |

## PostgreSQL: rust-postgres — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `UPDATE sessions SET previous_refresh_token_hash = refresh_token_hash, refresh_token_hash = $2, last_used_at = ` | 9646 | 303.8 | 59.4 | 31.495 | 189.7 | 100.0 |
| `SELECT user_id, (last_used_at IS NULL OR last_used_at < (now() - interval $2)) FROM api_tokens WHERE key_hash ` | 45120 | 125.5 | 24.5 | 2.783 | 99.0 | 100.0 |
| `UPDATE api_tokens SET last_used_at = now() WHERE key_hash = $1` | 1890 | 11.3 | 2.2 | 5.997 | 97.8 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 73836 | 9.9 | 1.9 | 0.134 | 45.3 | 100.0 |
| `SELECT s.id, to_char((s.created_at) AT TIME ZONE $4, $5) AS created_at, to_char((s.last_used_at) AT TIME ZONE ` | 1533 | 7.2 | 1.4 | 4.718 | 70.7 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 51533 | 7.0 | 1.4 | 0.135 | 26.4 | 100.0 |
| `SELECT count(*) FROM todos WHERE owner_id = $1 AND ($3) AND (title ILIKE $2 OR notes ILIKE $2)` | 73838 | 7.0 | 1.4 | 0.094 | 61.0 | 100.0 |
| `SELECT count(*) FROM todos WHERE owner_id = $1 AND (NOT is_done) AND (title ILIKE $2 OR notes ILIKE $2)` | 51536 | 6.4 | 1.2 | 0.124 | 23.1 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $4, ` | 792 | 4.7 | 0.9 | 5.989 | 81.4 | 100.0 |
| `SELECT count(*) FROM users WHERE email ILIKE $1 OR full_name ILIKE $1` | 792 | 4.6 | 0.9 | 5.863 | 78.6 | 100.0 |
| `SELECT count(*) FROM todos WHERE owner_id = $1` | 73564 | 4.3 | 0.8 | 0.058 | 19.3 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 429958 | 3.6 | 0.7 | 0.008 | 73.8 | 100.0 |

Active backends on db by wait event (mean over 454 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 2.84 |
| CPU | running | active | 2.12 |
| IO | WalSync | active | 0.77 |
| Client | ClientRead | idle in transaction | 0.20 |
| Client | ClientRead | active | 0.11 |
| CPU | running | idle in transaction | 0.05 |
| LWLock | WALWrite | idle in transaction | 0.00 |
| Timeout | VacuumDelay | active | 0.00 |

## PostgreSQL: django-postgres — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 1325244 | 20.4 | 51.2 | 49 |
| db-replica-1 | 780 | 0.0 | 0.0 | 8 |
| db-replica-2 | 780 | 0.0 | 0.0 | 8 |
| db-replica-3 | 780 | 0.0 | 0.0 | 8 |

## PostgreSQL: django-postgres — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `SELECT "sessions"."id", "sessions"."user_id", "sessions"."refresh_token_hash", "sessions"."previous_refresh_to` | 666 | 2.4 | 12.0 | 3.672 | 20.0 | 100.0 |
| `SELECT "users"."id", "users"."email", "users"."password_hash", "users"."full_name", "users"."email_verified", ` | 704 | 2.4 | 11.8 | 3.428 | 8.0 | 100.0 |
| `SELECT COUNT(*) AS "__count" FROM "users" WHERE (UPPER("users"."email"::text) LIKE UPPER($1) OR UPPER("users".` | 704 | 1.7 | 8.6 | 2.485 | 6.9 | 100.0 |
| `INSERT INTO "todos" ("owner_id", "title", "notes", "priority", "due_date", "is_done", "completed_at", "created` | 50592 | 1.5 | 7.4 | 0.030 | 3.6 | 100.0 |
| `SELECT COUNT(*) AS "__count" FROM "todos" WHERE "todos"."owner_id" = $1` | 75010 | 1.5 | 7.2 | 0.020 | 0.9 | 100.0 |
| `SELECT "users"."id", "users"."email", "users"."password_hash", "users"."full_name", "users"."email_verified", ` | 218668 | 1.4 | 6.9 | 0.006 | 2.9 | 100.0 |
| `UPDATE "todos" SET "title" = $1, "notes" = $2, "priority" = $3, "due_date" = $4, "is_done" = $5, "completed_at` | 49052 | 1.1 | 5.5 | 0.023 | 1.0 | 100.0 |
| `SELECT $1 AS "a" FROM "sessions" WHERE ("sessions"."id" = $2 AND "sessions"."last_used_at" > $3::timestamptz A` | 182559 | 1.1 | 5.4 | 0.006 | 0.8 | 100.0 |
| `SELECT "todos"."id", "todos"."owner_id", "todos"."title", "todos"."notes", "todos"."priority", "todos"."due_da` | 29211 | 1.0 | 5.1 | 0.036 | 0.9 | 100.0 |
| `SELECT COUNT(*) AS "__count" FROM "sessions" WHERE "sessions"."last_used_at" > $1::timestamptz` | 666 | 0.8 | 3.8 | 1.173 | 3.5 | 100.0 |
| `SELECT "todos"."id", "todos"."owner_id", "todos"."title", "todos"."notes", "todos"."priority", "todos"."due_da` | 66080 | 0.6 | 2.9 | 0.009 | 0.4 | 100.0 |
| `SELECT COUNT(*) AS "__count" FROM "todos" WHERE ("todos"."owner_id" = $1 AND NOT "todos"."is_done")` | 19512 | 0.6 | 2.8 | 0.029 | 1.2 | 100.0 |

Active backends on db by wait event (mean over 452 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| Client | ClientRead | idle in transaction | 1.72 |
| IO | WalSync | active | 0.39 |
| LWLock | WALWrite | active | 0.38 |
| CPU | running | active | 0.16 |
| Client | ClientRead | active | 0.05 |
| CPU | running | idle in transaction | 0.01 |
| IO | WalWrite | active | 0.00 |
| Timeout | VacuumDelay | active | 0.00 |

## PostgreSQL: bun-postgres — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 2452378 | 118.4 | 85.5 | 193 |
| db-replica-1 | 781 | 0.1 | 0.0 | 9 |
| db-replica-2 | 781 | 0.1 | 0.0 | 9 |
| db-replica-3 | 781 | 0.1 | 0.0 | 9 |

## PostgreSQL: bun-postgres — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 91266 | 16.2 | 13.7 | 0.178 | 88.5 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND ($3) AND (title ILIKE $2 OR notes ILIKE $2)` | 91266 | 13.5 | 11.4 | 0.148 | 81.0 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND (NOT is_done) AND (title ILIKE $2 OR notes ILIKE $2)` | 61762 | 12.2 | 10.3 | 0.198 | 81.4 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 61762 | 11.2 | 9.5 | 0.182 | 79.0 | 100.0 |
| `SELECT s.id, to_char((s.created_at) AT TIME ZONE $4, $5) AS created_at, to_char((s.last_used_at) AT TIME ZONE ` | 2289 | 9.6 | 8.1 | 4.189 | 44.2 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1` | 96975 | 9.2 | 7.7 | 0.094 | 55.3 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $4, ` | 1154 | 8.8 | 7.4 | 7.617 | 185.3 | 100.0 |
| `SELECT count(*) AS n FROM users WHERE email ILIKE $1 OR full_name ILIKE $1` | 1154 | 7.7 | 6.5 | 6.665 | 102.5 | 100.0 |
| `INSERT INTO todos (owner_id, title, notes, priority, due_date, is_done, completed_at) VALUES ($1, $2, $3, $4, ` | 122578 | 5.5 | 4.6 | 0.045 | 51.9 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 553644 | 4.5 | 3.8 | 0.008 | 81.5 | 100.0 |
| `SELECT $3 AS ok FROM sessions WHERE id = $1 AND user_id = $2 AND last_used_at > (now() - interval $4)` | 475763 | 4.2 | 3.6 | 0.009 | 85.4 | 100.0 |
| `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = ($6)::date, completed_at = CASE WHEN ($7)::` | 123222 | 4.2 | 3.6 | 0.034 | 57.2 | 100.0 |

Active backends on db by wait event (mean over 474 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 7.31 |
| Client | ClientRead | idle in transaction | 1.34 |
| IO | WalSync | active | 0.87 |
| CPU | running | active | 0.87 |
| Client | ClientRead | active | 0.12 |
| CPU | running | idle in transaction | 0.10 |
| LWLock | WALWrite | idle in transaction | 0.02 |
| IO | WalWrite | active | 0.00 |

## PostgreSQL: c-cluster — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 1324324 | 29.8 | 51.5 | 190 |
| db-replica-1 | 23076 | 3.6 | 0.0 | 10 |
| db-replica-2 | 19128 | 3.9 | 0.0 | 10 |
| db-replica-3 | 22201 | 3.3 | 0.0 | 10 |

## PostgreSQL: c-cluster — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 35670 | 4.9 | 16.6 | 0.138 | 44.8 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 35349 | 3.6 | 12.2 | 0.103 | 40.9 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND ($3) AND (title ILIKE $2 OR notes ILIKE $2)` | 35670 | 3.4 | 11.4 | 0.095 | 44.3 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1` | 68402 | 3.2 | 10.9 | 0.047 | 33.9 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND (NOT is_done) AND (title ILIKE $2 OR notes ILIKE $2)` | 35349 | 3.2 | 10.8 | 0.091 | 43.2 | 100.0 |
| `INSERT INTO todos(owner_id, title, notes, priority, due_date, is_done, completed_at) VALUES ($1, $2, $3, $4, (` | 67415 | 2.2 | 7.5 | 0.033 | 40.1 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 305167 | 2.2 | 7.4 | 0.007 | 33.5 | 100.0 |
| `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = $6, completed_at = CASE WHEN ($7)::boolean ` | 64374 | 1.8 | 6.1 | 0.028 | 39.5 | 100.0 |
| `SELECT $3 FROM sessions WHERE id = $1 AND user_id = $2 AND last_used_at > (now() - interval $4)` | 262402 | 1.5 | 4.9 | 0.006 | 12.2 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $3) AS due_date, is_done, to_char((completed_at) AT TIME ` | 72283 | 0.7 | 2.5 | 0.010 | 36.2 | 100.0 |
| `DELETE FROM todos WHERE id = $1 AND owner_id = $2` | 53885 | 0.5 | 1.8 | 0.010 | 31.5 | 100.0 |
| `SELECT $2 FROM users WHERE id = $1 FOR UPDATE` | 67415 | 0.5 | 1.8 | 0.008 | 32.9 | 100.0 |

Active backends on db by wait event (mean over 332 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 1.89 |
| CPU | running | active | 0.78 |
| IO | WalSync | active | 0.76 |
| Client | ClientRead | idle in transaction | 0.32 |
| CPU | running | idle in transaction | 0.06 |
| Client | ClientRead | active | 0.05 |
| Timeout | VacuumDelay | active | 0.01 |
| IO | WalWrite | active | 0.00 |

Active backends on db-replica-1 by wait event (mean over 18 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.11 |

Active backends on db-replica-2 by wait event (mean over 12 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 0.92 |
| Client | ClientRead | active | 0.08 |

Active backends on db-replica-3 by wait event (mean over 13 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.00 |

## PostgreSQL: rust-cluster — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 1824688 | 312.0 | 79.9 | 160 |
| db-replica-1 | 42643 | 7.7 | 0.0 | 14 |
| db-replica-2 | 44349 | 8.1 | 0.0 | 14 |
| db-replica-3 | 37258 | 7.1 | 0.0 | 13 |

## PostgreSQL: rust-cluster — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `UPDATE sessions SET previous_refresh_token_hash = refresh_token_hash, refresh_token_hash = $2, last_used_at = ` | 9469 | 172.2 | 55.2 | 18.188 | 108.3 | 100.0 |
| `SELECT user_id, (last_used_at IS NULL OR last_used_at < (now() - interval $2)) FROM api_tokens WHERE key_hash ` | 52977 | 98.1 | 31.5 | 1.853 | 89.5 | 100.0 |
| `UPDATE api_tokens SET last_used_at = now() WHERE key_hash = $1` | 1890 | 7.7 | 2.5 | 4.074 | 89.0 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 39048 | 4.8 | 1.5 | 0.123 | 3.6 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 38362 | 3.8 | 1.2 | 0.099 | 3.7 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 438965 | 3.4 | 1.1 | 0.008 | 7.0 | 100.0 |
| `SELECT count(*) FROM todos WHERE owner_id = $1 AND (NOT is_done) AND (title ILIKE $2 OR notes ILIKE $2)` | 38466 | 3.3 | 1.1 | 0.086 | 19.1 | 100.0 |
| `SELECT count(*) FROM todos WHERE owner_id = $1 AND ($3) AND (title ILIKE $2 OR notes ILIKE $2)` | 39176 | 3.3 | 1.0 | 0.083 | 28.8 | 100.0 |
| `INSERT INTO todos(owner_id, title, notes, priority, due_date, is_done, completed_at) VALUES ($1, $2, $3, $4, (` | 96283 | 3.2 | 1.0 | 0.033 | 36.2 | 100.0 |
| `SELECT count(*) FROM todos WHERE owner_id = $1` | 73308 | 2.7 | 0.9 | 0.037 | 5.4 | 100.0 |
| `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = ($6)::date, completed_at = CASE WHEN ($7)::` | 96503 | 2.6 | 0.8 | 0.027 | 9.2 | 100.0 |
| `SELECT $3 FROM sessions WHERE id = $1 AND user_id = $2 AND last_used_at > (now() - interval $4)` | 379439 | 2.6 | 0.8 | 0.007 | 8.7 | 100.0 |

Active backends on db by wait event (mean over 426 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 2.97 |
| CPU | running | active | 1.41 |
| IO | WalSync | active | 0.81 |
| Client | ClientRead | idle in transaction | 0.33 |
| Client | ClientRead | active | 0.09 |
| CPU | running | idle in transaction | 0.05 |
| IO | WalWrite | active | 0.01 |
| Buffer | BufferExclusive | active | 0.01 |

Active backends on db-replica-1 by wait event (mean over 21 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.00 |

Active backends on db-replica-2 by wait event (mean over 10 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.00 |

Active backends on db-replica-3 by wait event (mean over 7 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.00 |

## PostgreSQL: django-cluster — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 1337819 | 12.4 | 57.3 | 54 |
| db-replica-1 | 34837 | 2.5 | 0.0 | 9 |
| db-replica-2 | 50617 | 4.0 | 0.0 | 9 |
| db-replica-3 | 34121 | 2.9 | 0.0 | 9 |

## PostgreSQL: django-cluster — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `INSERT INTO "todos" ("owner_id", "title", "notes", "priority", "due_date", "is_done", "completed_at", "created` | 53850 | 1.6 | 12.9 | 0.030 | 1.6 | 100.0 |
| `SELECT "users"."id", "users"."email", "users"."password_hash", "users"."full_name", "users"."email_verified", ` | 233535 | 1.4 | 11.5 | 0.006 | 1.0 | 100.0 |
| `SELECT COUNT(*) AS "__count" FROM "todos" WHERE "todos"."owner_id" = $1` | 56634 | 1.3 | 10.5 | 0.023 | 1.6 | 100.0 |
| `UPDATE "todos" SET "title" = $1, "notes" = $2, "priority" = $3, "due_date" = $4, "is_done" = $5, "completed_at` | 52821 | 1.3 | 10.1 | 0.024 | 2.9 | 100.0 |
| `SELECT $1 AS "a" FROM "sessions" WHERE ("sessions"."id" = $2 AND "sessions"."last_used_at" > $3::timestamptz A` | 197320 | 1.1 | 9.2 | 0.006 | 5.3 | 100.0 |
| `SELECT "todos"."id", "todos"."owner_id", "todos"."title", "todos"."notes", "todos"."priority", "todos"."due_da` | 67850 | 0.6 | 4.8 | 0.009 | 0.6 | 100.0 |
| `SELECT "todos"."id", "todos"."owner_id", "todos"."title", "todos"."notes", "todos"."priority", "todos"."due_da` | 12378 | 0.6 | 4.6 | 0.046 | 0.7 | 100.0 |
| `SELECT "users"."id", "users"."email", "users"."password_hash", "users"."full_name", "users"."email_verified", ` | 53850 | 0.5 | 3.9 | 0.009 | 0.3 | 100.0 |
| `SELECT COUNT(*) AS "__count" FROM "todos" WHERE ("todos"."owner_id" = $1 AND NOT "todos"."is_done")` | 14423 | 0.5 | 3.9 | 0.033 | 0.4 | 100.0 |
| `SELECT "todos"."id", "todos"."owner_id", "todos"."title", "todos"."notes", "todos"."priority", "todos"."due_da` | 14423 | 0.5 | 3.9 | 0.033 | 0.4 | 100.0 |
| `SELECT "api_tokens"."id" AS "id", "api_tokens"."user_id" AS "user_id", "api_tokens"."last_used_at" AS "last_us` | 36215 | 0.4 | 3.5 | 0.012 | 2.5 | 100.0 |
| `UPDATE "sessions" SET "previous_refresh_token_hash" = $1, "refresh_token_hash" = $2, "last_used_at" = $3::time` | 8250 | 0.4 | 2.8 | 0.043 | 2.6 | 100.0 |

Active backends on db by wait event (mean over 472 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| Client | ClientRead | idle in transaction | 1.71 |
| LWLock | WALWrite | active | 0.87 |
| IO | WalSync | active | 0.66 |
| CPU | running | active | 0.20 |
| Client | ClientRead | active | 0.05 |
| CPU | running | idle in transaction | 0.02 |
| LWLock | WALWrite | idle in transaction | 0.01 |
| Timeout | VacuumDelay | active | 0.00 |

Active backends on db-replica-1 by wait event (mean over 5 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.00 |

Active backends on db-replica-2 by wait event (mean over 10 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.00 |

Active backends on db-replica-3 by wait event (mean over 13 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.00 |

## PostgreSQL: bun-cluster — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 2248214 | 63.7 | 94.5 | 185 |
| db-replica-1 | 41821 | 11.3 | 0.0 | 12 |
| db-replica-2 | 50889 | 12.4 | 0.0 | 12 |
| db-replica-3 | 33511 | 9.1 | 0.0 | 12 |

## PostgreSQL: bun-cluster — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 49514 | 10.0 | 15.7 | 0.201 | 36.5 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $5) AS due_date, is_done, to_char((completed_at) AT TIME ` | 47665 | 8.5 | 13.3 | 0.178 | 37.1 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND ($3) AND (title ILIKE $2 OR notes ILIKE $2)` | 49514 | 8.4 | 13.1 | 0.169 | 38.5 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1 AND (NOT is_done) AND (title ILIKE $2 OR notes ILIKE $2)` | 47665 | 8.3 | 13.1 | 0.175 | 37.6 | 100.0 |
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1` | 90914 | 6.7 | 10.5 | 0.074 | 40.5 | 100.0 |
| `INSERT INTO todos (owner_id, title, notes, priority, due_date, is_done, completed_at) VALUES ($1, $2, $3, $4, ` | 119415 | 4.5 | 7.0 | 0.037 | 29.7 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 534698 | 3.9 | 6.1 | 0.007 | 31.0 | 100.0 |
| `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = ($6)::date, completed_at = CASE WHEN ($7)::` | 118828 | 3.6 | 5.7 | 0.031 | 35.5 | 100.0 |
| `SELECT $3 AS ok FROM sessions WHERE id = $1 AND user_id = $2 AND last_used_at > (now() - interval $4)` | 460705 | 3.0 | 4.8 | 0.007 | 27.5 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $3) AS due_date, is_done, to_char((completed_at) AT TIME ` | 144531 | 1.5 | 2.4 | 0.011 | 31.2 | 100.0 |
| `SELECT $2 AS ok FROM users WHERE id = $1 FOR UPDATE` | 119415 | 1.3 | 2.0 | 0.011 | 29.2 | 100.0 |
| `DELETE FROM todos WHERE id = $1 AND owner_id = $2` | 80471 | 0.8 | 1.3 | 0.010 | 3.3 | 100.0 |

Active backends on db by wait event (mean over 402 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 5.16 |
| Client | ClientRead | idle in transaction | 2.70 |
| IO | WalSync | active | 0.82 |
| CPU | running | active | 0.49 |
| CPU | running | idle in transaction | 0.10 |
| Client | ClientRead | active | 0.09 |
| IO | WalWrite | active | 0.01 |
| LWLock | WALWrite | idle in transaction | 0.00 |

Active backends on db-replica-1 by wait event (mean over 31 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.16 |
| Client | ClientRead | active | 0.03 |

Active backends on db-replica-2 by wait event (mean over 24 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.54 |

Active backends on db-replica-3 by wait event (mean over 23 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.22 |
| Client | ClientRead | active | 0.04 |

## Unexpected responses (first lines of the k6 log)

- **c-postgres**: 0 auth.refresh ×7070, 0 auth.login ×3355, time="2026-11-28T02:17:42+01:00" level=warning msg="Request Failed" error="unexp ×3143, time="2026-11-28T02:17:39+01:00" level=warning msg="Request Failed" error="unexp ×3036, time="2026-11-28T02:17:23+01:00" level=warning msg="Request Failed" error="unexp ×2986, time="2026-11-28T02:17:56+01:00" level=warning msg="Request Failed" error="unexp ×2924, time="2026-11-28T02:17:45+01:00" level=warning msg="Request Failed" error="unexp ×2916, time="2026-11-28T02:17:58+01:00" level=warning msg="Request Failed" error="unexp ×2897
- **rust-postgres**: 401 todos.toggle ×1133, 401 todos.update ×896, 401 todos.get ×548, 401 todos.delete ×545, 401 todos.filter ×493, 0 auth.refresh ×450, 0 todos.toggle ×388, 401 todos.search ×349
- **django-postgres**: 0 auth.refresh ×3694, 0 auth.login ×2939, 0 script.list ×765, 0 script.create ×706, 0 todos.list ×696, 0 todos.create ×584, 0 plans.list ×231, 0 me.get ×174
- **bun-postgres**: 0 todos.delete ×164, 0 todos.toggle ×140, 0 todos.filter ×103, 0 todos.create ×94, 0 todos.search ×91, 0 todos.update ×57, 0 sessions.list ×45, 0 auth.refresh ×42
- **c-cluster**: 0 auth.refresh ×6846, time="2026-11-28T02:43:41+01:00" level=warning msg="Request Failed" error="unexp ×3628, 0 auth.login ×3324, time="2026-11-28T02:43:44+01:00" level=warning msg="Request Failed" error="unexp ×3124, time="2026-11-28T02:44:01+01:00" level=warning msg="Request Failed" error="unexp ×3063, time="2026-11-28T02:44:07+01:00" level=warning msg="Request Failed" error="unexp ×3030, time="2026-11-28T02:44:13+01:00" level=warning msg="Request Failed" error="unexp ×3011, time="2026-11-28T02:44:10+01:00" level=warning msg="Request Failed" error="unexp ×2971
- **rust-cluster**: 401 todos.delete ×603, 0 auth.refresh ×563, 401 todos.filter ×418, 401 todos.toggle ×356, 401 todos.search ×326, 0 todos.toggle ×126, 0 todos.delete ×126, 0 script.list ×119
- **django-cluster**: 0 auth.refresh ×3480, 0 auth.login ×2727, 0 todos.list ×786, 0 script.list ×774, 0 script.create ×739, 0 todos.create ×588, 0 plans.list ×245, 0 me.get ×159
- **bun-cluster**: 0 auth.refresh ×853, 0 todos.toggle ×209, 0 todos.filter ×206, 0 todos.delete ×185, 0 script.list ×171, 0 todos.create ×123, 0 todos.search ×117, 0 auth.login ×107
- **c-sqlite**: 0 auth.refresh ×6899, 0 auth.login ×3463, time="2026-11-28T03:10:00+01:00" level=warning msg="Request Failed" error="unexp ×3355, time="2026-11-28T03:10:20+01:00" level=warning msg="Request Failed" error="unexp ×3189, time="2026-11-28T03:10:03+01:00" level=warning msg="Request Failed" error="unexp ×3078, time="2026-11-28T03:10:23+01:00" level=warning msg="Request Failed" error="unexp ×3033, time="2026-11-28T03:10:26+01:00" level=warning msg="Request Failed" error="unexp ×2956, time="2026-11-28T03:10:36+01:00" level=warning msg="Request Failed" error="unexp ×2952
- **rust-sqlite**: 0 auth.refresh ×420, 0 todos.toggle ×167, 0 todos.create ×141, 0 todos.delete ×137, 0 todos.update ×104, 0 todos.filter ×91, 0 todos.search ×85, 0 todos.get ×74
- **django-sqlite**: 0 auth.refresh ×3797, 0 auth.login ×2770, 0 script.list ×867, 0 todos.create ×707, 0 script.create ×707, 0 todos.list ×673, 401 todos.toggle ×276, 0 plans.list ×273
- **bun-sqlite**: 0 todos.toggle ×192, 0 todos.delete ×153, 0 todos.filter ×133, 0 todos.search ×88, 0 todos.create ×88, 0 todos.update ×79, 0 todos.get ×54, 0 auth.refresh ×35

---

# Експеримент: READ_AFTER_WRITE_SECONDS=0 (rust, bun на кластері)
## 1. Steps of concurrent users (think time ≈1 s between actions)

| config | users | req/s | p50 ms | p95 ms | p99 ms | failed % | API CPU % | API mem MiB | PG CPU % | SLO |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| rust-cluster | 200 | 153 | 3.8 | 130.7 | 743.6 | 0.00 | 9 | 50 | 37 | ✅ |
| rust-cluster | 400 | 299 | 2.4 | 331.6 | 1 523.0 | 0.03 | 9 | 79 | 38 | ✅ |
| rust-cluster | 800 | 581 | 2.0 | 619.4 | 2 807.1 | 0.00 | 16 | 95 | 70 | ❌ |
| rust-cluster | 1600 | 1 112 | 2.0 | 1 146.0 | 4 245.0 | 0.25 | 33 | 165 | 118 | ❌ |
| rust-cluster | 3200 | 1 928 | 4.0 | 3 136.2 | 8 096.4 | 0.53 | 68 | 246 | 202 | ❌ |
| rust-cluster | 6400 | 2 245 | 829.9 | 7 361.4 | 11 210.1 | 5.31 | 97 | 429 | 220 | ❌ |
| bun-cluster | 200 | 156 | 3.3 | 36.1 | 136.2 | 0.00 | 17 | 142 | 28 | ✅ |
| bun-cluster | 400 | 310 | 2.1 | 30.1 | 66.7 | 0.00 | 15 | 159 | 25 | ✅ |
| bun-cluster | 800 | 621 | 1.5 | 36.2 | 131.4 | 0.00 | 23 | 179 | 37 | ✅ |
| bun-cluster | 1600 | 1 236 | 1.4 | 78.3 | 845.8 | 1.08 | 61 | 236 | 61 | ❌ |
| bun-cluster | 3200 | 2 406 | 2.5 | 370.8 | 733.1 | 0.00 | 93 | 267 | 107 | ✅ |
| bun-cluster | 6400 | 3 735 | 7.1 | 2 304.1 | 4 886.1 | 0.01 | 158 | 330 | 157 | ❌ |

## 2. Capacity, peak throughput, password hashing

| config | max users in SLO | req/s there | peak req/s (64 VU, no think) | peak p95 ms | peak API CPU % | logins/s | login p95 ms | cgroup peak MiB (incl. page cache) | OOM | DB size MiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| rust-cluster | 400 | 299 | 4 187 | 25.4 | 75 | 153 | 210.8 | 434 | no | 86 |
| bun-cluster | 3200 | 2 406 | 6 140 | 18.6 | 97 | 119 | 378.8 | 372 | no | 80 |

## 3. Resource cost

| config | scenario | req/s | API CPU % | API CPU-s / 1000 req | PG CPU-s / 1000 req | API mem MiB | threads/PIDs |
|---|---:|---:|---:|---:|---:|---:|---:|
| rust-cluster | s0800 | 581 | 16 | 0.28 | 1.20 | 95 | 6 |
| rust-cluster | max | 4 187 | 75 | 0.18 | 0.55 | 363 | 5 |
| bun-cluster | s0800 | 621 | 23 | 0.37 | 0.59 | 179 | 23 |
| bun-cluster | max | 6 140 | 97 | 0.16 | 0.45 | 192 | 23 |

## 4. Where request time goes, by load (Server-Timing, mean ms per request)

`outside` = k6 duration − server total: accept queue, waiting for a worker/thread, network. `pool` = waiting for a DB connection (C only; Rust counts it inside `db`, Django has none). `hash` includes waiting for a HASH_CONCURRENCY slot. `(sql)` = Rust on PostgreSQL only: statement execution as sqlx reports it, inside `db`.

| config | scenario | server total | db | (sql) | pool | hash | app | outside | queries/req | p95 client |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| rust-cluster | s0200 | 29.71 | 28.93 | 5.02 | 0.00 | 0.20 | 0.59 | 2.87 | 4.1 | 130.7 |
| rust-cluster | s0400 | 58.00 | 57.44 | 4.06 | 0.00 | 0.12 | 0.44 | 2.12 | 4.1 | 331.6 |
| rust-cluster | s0800 | 103.34 | 102.58 | 3.68 | 0.00 | 0.11 | 0.64 | 7.02 | 4.1 | 619.4 |
| rust-cluster | s1600 | 164.66 | 162.32 | 3.07 | 0.00 | 0.16 | 2.18 | 5.84 | 4.1 | 1 146.0 |
| rust-cluster | s3200 | 458.56 | 446.53 | 4.53 | 0.00 | 0.92 | 11.11 | 7.66 | 4.0 | 3 136.2 |
| rust-cluster | s6400 | 1 798.42 | 1 726.87 | 5.90 | 0.00 | 29.14 | 42.40 | 6.42 | 3.9 | 7 361.4 |
| rust-cluster | max | 14.72 | 14.14 | 2.78 | 0.00 | 0.00 | 0.58 | 0.38 | 4.2 | 25.4 |
| rust-cluster | login | 105.01 | 8.81 | 7.17 | 0.00 | 95.95 | 0.25 | 1.42 | 3.9 | 210.8 |
| bun-cluster | s0200 | 6.42 | 5.33 | 0.00 | 0.00 | 0.26 | 0.83 | 2.42 | 3.8 | 36.1 |
| bun-cluster | s0400 | 4.83 | 4.09 | 0.00 | 0.00 | 0.20 | 0.54 | 1.07 | 3.8 | 30.1 |
| bun-cluster | s0800 | 4.60 | 4.03 | 0.00 | 0.00 | 0.15 | 0.42 | 6.90 | 3.8 | 36.2 |
| bun-cluster | s1600 | 31.09 | 8.15 | 0.00 | 0.00 | 22.24 | 0.70 | 4.87 | 3.9 | 78.3 |
| bun-cluster | s3200 | 54.29 | 49.74 | 0.00 | 0.00 | 0.20 | 4.35 | 9.10 | 3.8 | 370.8 |
| bun-cluster | s6400 | 435.43 | 395.77 | 0.00 | 0.00 | 0.90 | 38.77 | 23.93 | 3.8 | 2 304.1 |
| bun-cluster | max | 9.54 | 8.25 | 0.00 | 0.00 | 0.00 | 1.30 | 0.68 | 4.0 | 18.6 |
| bun-cluster | login | 136.43 | 7.61 | 0.00 | 0.00 | 128.69 | 0.12 | 1.11 | 3.9 | 378.8 |

## 5. Endpoints at s0800 (p95 ms, client side)

| endpoint | rust-cluster | bun-cluster | count (rust-cluster) |
|---|---:|---:|---:|
| admin.sessions | 27.5 | 29.2 | 75 |
| admin.user_sessions | 2.8 | 3.4 | 77 |
| admin.users | 1 488.5 | 106.2 | 77 |
| auth.login | 18.1 | 23.0 | 100 |
| auth.refresh | 2 896.3 | 1 018.4 | 640 |
| auth.reset_confirm | 15.1 | 20.4 | 40 |
| auth.reset_request | 3.4 | 3.6 | 41 |
| auth.signup | 581.0 | 37.1 | 80 |
| auth.verify | 6.0 | 7.2 | 75 |
| me.get | 2 908.8 | 77.5 | 624 |
| me.password | 31.4 | 35.0 | 10 |
| me.patch | 4.2 | 3.7 | 70 |
| me.plan | 3.9 | 3.5 | 104 |
| plans.list | 219.0 | 209.0 | 184 |
| script.create | 7.8 | 4.1 | 1 689 |
| script.delete | 6.0 | 3.4 | 1 689 |
| script.list | 3 196.0 | 152.9 | 827 |
| script.update | 6.7 | 3.8 | 827 |
| sessions.list | 1.7 | 1.2 | 204 |
| sessions.logout | 3.6 | 3.3 | 60 |
| todos.create | 4.9 | 4.2 | 3 678 |
| todos.delete | 4.0 | 3.5 | 1 073 |
| todos.filter | 2.0 | 1.4 | 1 050 |
| todos.get | 1.5 | 1.0 | 2 295 |
| todos.list | 153.1 | 43.9 | 2 425 |
| todos.search | 2.1 | 1.3 | 721 |
| todos.toggle | 3.8 | 3.5 | 2 192 |
| todos.update | 3.8 | 3.6 | 2 262 |
| tokens.list | 1.9 | 1.0 | 62 |

### Breakdown per endpoint at s0800 (mean ms: db / pool / hash / app / outside, queries)


**rust-cluster**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 1 400.94 | 0.00 | 0.00 | 0.02 | 197.01 | 1.0 |
| me.get | 1 570.17 | 0.00 | 0.00 | 0.02 | 1.10 | 3.0 |
| script.list | 433.87 | 0.00 | 0.00 | 0.04 | 28.60 | 4.1 |
| admin.users | 261.93 | 0.00 | 0.00 | 0.04 | 0.29 | 4.0 |
| auth.signup | 8.35 | 0.00 | 11.22 | 74.10 | 0.29 | 4.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.02 | 40.81 | 0.0 |
| todos.list | 39.08 | 0.00 | 0.00 | 0.06 | 0.26 | 4.0 |
| me.password | 1.14 | 0.00 | 21.46 | 2.54 | 0.26 | 5.0 |
| admin.sessions | 23.53 | 0.00 | 0.00 | 0.10 | 0.25 | 4.0 |
| auth.login | 3.93 | 0.00 | 10.85 | 0.11 | 0.24 | 5.0 |
| auth.reset_confirm | 0.92 | 0.00 | 11.01 | 1.33 | 0.21 | 6.0 |
| script.create | 3.01 | 0.00 | 0.00 | 1.82 | 0.27 | 5.8 |
| script.update | 4.19 | 0.00 | 0.00 | 0.01 | 0.27 | 4.0 |
| script.delete | 3.44 | 0.00 | 0.00 | 0.01 | 0.25 | 3.0 |

**bun-cluster**

| endpoint | db | pool | hash | app | outside | queries |
|---|---:|---:|---:|---:|---:|---:|
| auth.refresh | 41.88 | 0.00 | 0.00 | 0.05 | 195.85 | 1.0 |
| plans.list | 0.00 | 0.00 | 0.00 | 0.02 | 69.81 | 0.0 |
| script.list | 12.87 | 0.00 | 0.00 | 0.05 | 28.70 | 4.1 |
| me.get | 31.57 | 0.00 | 0.00 | 0.07 | 1.94 | 3.0 |
| me.password | 0.52 | 0.00 | 30.45 | 1.26 | 0.28 | 4.0 |
| admin.sessions | 24.43 | 0.00 | 0.00 | 0.09 | 0.25 | 4.0 |
| auth.signup | 6.75 | 0.00 | 16.43 | 0.33 | 0.46 | 4.0 |
| admin.users | 21.73 | 0.00 | 0.00 | 0.07 | 0.40 | 4.0 |
| auth.login | 3.53 | 0.00 | 16.08 | 0.11 | 0.25 | 5.0 |
| auth.reset_confirm | 0.73 | 0.00 | 15.58 | 1.82 | 0.27 | 5.0 |
| todos.list | 6.05 | 0.00 | 0.00 | 0.06 | 0.63 | 4.0 |
| auth.verify | 5.37 | 0.00 | 0.00 | 0.08 | 0.24 | 2.0 |
| script.create | 0.54 | 0.00 | 0.00 | 1.72 | 0.27 | 4.8 |
| todos.create | 0.49 | 0.00 | 0.00 | 1.60 | 0.25 | 4.8 |

## PostgreSQL: rust-cluster — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 1633209 | 357.7 | 68.3 | 111 |
| db-replica-1 | 88245 | 12.9 | 0.0 | 35 |
| db-replica-2 | 84339 | 12.7 | 0.0 | 39 |
| db-replica-3 | 123364 | 17.7 | 0.0 | 44 |

## PostgreSQL: rust-cluster — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `UPDATE sessions SET previous_refresh_token_hash = refresh_token_hash, refresh_token_hash = $2, last_used_at = ` | 8723 | 218.3 | 61.0 | 25.021 | 181.5 | 100.0 |
| `SELECT user_id, (last_used_at IS NULL OR last_used_at < (now() - interval $2)) FROM api_tokens WHERE key_hash ` | 47608 | 110.3 | 30.8 | 2.317 | 99.4 | 100.0 |
| `UPDATE api_tokens SET last_used_at = now() WHERE key_hash = $1` | 1890 | 8.7 | 2.4 | 4.596 | 91.9 | 100.0 |
| `SELECT count(*) FROM todos WHERE owner_id = $1` | 77780 | 4.6 | 1.3 | 0.060 | 3.2 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 432688 | 3.5 | 1.0 | 0.008 | 45.0 | 100.0 |
| `INSERT INTO todos(owner_id, title, notes, priority, due_date, is_done, completed_at) VALUES ($1, $2, $3, $4, (` | 95334 | 3.0 | 0.8 | 0.032 | 34.5 | 100.0 |
| `SELECT $3 FROM sessions WHERE id = $1 AND user_id = $2 AND last_used_at > (now() - interval $4)` | 377478 | 2.7 | 0.7 | 0.007 | 67.1 | 100.0 |
| `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = ($6)::date, completed_at = CASE WHEN ($7)::` | 94893 | 2.6 | 0.7 | 0.028 | 40.0 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $3) AS due_date, is_done, to_char((completed_at) AT TIME ` | 94893 | 1.0 | 0.3 | 0.010 | 3.8 | 100.0 |
| `SELECT $2 FROM users WHERE id = $1 FOR UPDATE` | 95334 | 0.8 | 0.2 | 0.008 | 5.2 | 100.0 |
| `DELETE FROM todos WHERE id = $1 AND owner_id = $2` | 63929 | 0.7 | 0.2 | 0.011 | 30.3 | 100.0 |
| `INSERT INTO sessions (user_id, refresh_token_hash, user_agent, ip) VALUES ($1, $2, $3, $4) RETURNING id` | 7910 | 0.4 | 0.1 | 0.047 | 1.6 | 100.0 |

Active backends on db by wait event (mean over 422 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 2.46 |
| CPU | running | active | 1.66 |
| IO | WalSync | active | 0.76 |
| Client | ClientRead | idle in transaction | 0.32 |
| Client | ClientRead | active | 0.09 |
| CPU | running | idle in transaction | 0.03 |
| Buffer | BufferShared | active | 0.01 |
| IO | WalSync | idle in transaction | 0.01 |

Active backends on db-replica-1 by wait event (mean over 38 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.00 |
| Client | ClientRead | active | 0.05 |

Active backends on db-replica-2 by wait event (mean over 17 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.00 |
| Client | ClientRead | active | 0.12 |

Active backends on db-replica-3 by wait event (mean over 42 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.07 |
| Client | ClientRead | active | 0.02 |

## PostgreSQL: bun-cluster — work per node (pg_stat_statements, top 40 per node)

| node | calls | exec s | WAL MiB | CPU % at max |
|---|---:|---:|---:|---:|
| db | 2270607 | 33.4 | 94.8 | 116 |
| db-replica-1 | 150339 | 28.9 | 0.0 | 58 |
| db-replica-2 | 146619 | 28.4 | 0.0 | 53 |
| db-replica-3 | 122673 | 23.9 | 0.0 | 50 |

## PostgreSQL: bun-cluster — top statements by total time (primary)

| query | calls | total s | % of top-40 | mean ms | max ms | cache hit % |
|---|---:|---:|---:|---:|---:|---:|
| `SELECT count(*) AS n FROM todos WHERE owner_id = $1` | 104390 | 9.2 | 27.6 | 0.088 | 9.3 | 100.0 |
| `INSERT INTO todos (owner_id, title, notes, priority, due_date, is_done, completed_at) VALUES ($1, $2, $3, $4, ` | 133160 | 5.0 | 15.1 | 0.038 | 9.4 | 100.0 |
| `SELECT id, email, full_name, email_verified, plan, is_admin, is_active, to_char((created_at) AT TIME ZONE $2, ` | 607002 | 4.5 | 13.3 | 0.007 | 9.2 | 100.0 |
| `UPDATE todos SET title = $3, notes = $4, priority = $5, due_date = ($6)::date, completed_at = CASE WHEN ($7)::` | 134128 | 4.1 | 12.2 | 0.030 | 5.8 | 100.0 |
| `SELECT $3 AS ok FROM sessions WHERE id = $1 AND user_id = $2 AND last_used_at > (now() - interval $4)` | 529343 | 3.7 | 11.0 | 0.007 | 7.6 | 100.0 |
| `SELECT id, title, notes, priority, to_char(due_date, $3) AS due_date, is_done, to_char((completed_at) AT TIME ` | 134142 | 1.5 | 4.5 | 0.011 | 6.3 | 100.0 |
| `SELECT $2 AS ok FROM users WHERE id = $1 FOR UPDATE` | 133160 | 1.4 | 4.3 | 0.011 | 6.5 | 100.0 |
| `DELETE FROM todos WHERE id = $1 AND owner_id = $2` | 94980 | 1.0 | 3.1 | 0.011 | 3.8 | 100.0 |
| `SELECT user_id, (last_used_at IS NULL OR last_used_at < (now() - interval $2)) AS stale FROM api_tokens WHERE ` | 71680 | 0.8 | 2.3 | 0.010 | 4.6 | 100.0 |
| `UPDATE sessions SET previous_refresh_token_hash = refresh_token_hash, refresh_token_hash = $2, last_used_at = ` | 9592 | 0.5 | 1.6 | 0.055 | 6.2 | 100.0 |
| `INSERT INTO sessions (user_id, refresh_token_hash, user_agent, ip) VALUES ($1, $2, $3, $4) RETURNING id` | 6512 | 0.4 | 1.1 | 0.056 | 24.2 | 100.0 |
| `UPDATE users SET last_login_at = now() WHERE id = $1` | 5351 | 0.2 | 0.7 | 0.044 | 1.3 | 100.0 |

Active backends on db by wait event (mean over 408 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| LWLock | WALWrite | active | 5.63 |
| Client | ClientRead | idle in transaction | 1.60 |
| IO | WalSync | active | 0.90 |
| CPU | running | active | 0.26 |
| CPU | running | idle in transaction | 0.09 |
| Client | ClientRead | active | 0.08 |
| IO | WalWrite | active | 0.01 |
| LWLock | WALWrite | idle in transaction | 0.01 |

Active backends on db-replica-1 by wait event (mean over 64 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.27 |
| Client | ClientRead | active | 0.03 |

Active backends on db-replica-2 by wait event (mean over 64 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.23 |
| Client | ClientRead | active | 0.05 |

Active backends on db-replica-3 by wait event (mean over 50 samples, all scenarios):

| wait type | event | state | avg active |
|---|---:|---:|---:|
| CPU | running | active | 1.32 |

## Unexpected responses (first lines of the k6 log)

- **rust-cluster**: 0 auth.refresh ×1336, 401 todos.toggle ×731, 401 todos.delete ×714, 401 todos.filter ×583, 401 todos.search ×451, 0 script.list ×297, 0 todos.delete ×247, 401 todos.update ×206
- **bun-cluster**: 0 auth.refresh ×447, 0 todos.delete ×141, 0 todos.toggle ×131, 0 todos.filter ×104, 0 todos.search ×91, 0 script.list ×63, 0 todos.create ×57, 0 todos.update ×50
