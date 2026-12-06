Label: **PILOT** (fewer than 30 trials per condition: no confidence interval is reported, P-A12-1)
Measured window: lka cycles 200..6199 per trial; warn threshold 3100 us (FRESH and e2e > warn); miss = gw LATE (e2e > 5000 us or no command by the deadline) or no verdict row.
R0-cpu1 is the same configuration as C2 (rc2 on CPU 1) and reuses its trials: R0-cpu1 = C2.

### Side by side (all cycles; percentiles nearest-rank, each with its n)

| group | trials | misses / cycles | warnings / cycles | p50 | p95 | p99 | p99.9 | max | n | censored |
|---|---|---|---|---|---|---|---|---|---|---|
| RC3-2500 | 2 | 0 / 12000 | 1162 / 12000 | 1263 | 3678 | 3868 | 3945 | 4452 | 12000 | 0 |

### Fresh-only secondary line (FRESH cycles only)

| group | n | p50 | p95 | p99 | p99.9 | max |
|---|---|---|---|---|---|---|
| RC3-2500 | 12000 | 1263 | 3678 | 3868 | 3945 | 4452 |

### mirror_ctl over the same window (response_us; its own deadline/warn columns)

| group | late / cycles | warn / cycles | p50 | p99 | max | n |
|---|---|---|---|---|---|---|
| RC3-2500 | 0 / 2400 | 0 / 2400 | 1095 | 1203 | 1301 | 2400 |

No confidence interval: PILOT data (P-A12-1); the bootstrap is implemented and unit-tested but not applied.

### Per trial

| trial | group | cycles | misses (late + no verdict) | warnings | mean | p50 | p95 | p99 | max | jitter max | wake p50/p99/max | mirror late | plant skipped_wakes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| a13rc3dc-b0-s8-20261206T055025/t01 | RC3-2500 | 6000 | 0 (0 + 0) | 603 | 1529.6 (n=6000) | 1174 | 3640 | 3705 | 4366 | 2521 | 49/2570/2627 | 0 | 39 |
| a13rc3dc-b0-s8-20261206T055025/t02 | RC3-2500 | 6000 | 0 (0 + 0) | 559 | 1669.2 (n=6000) | 1349 | 3794 | 3887 | 4452 | 2520 | 66/2585/2708 | 0 | 59 |

### Histograms (all cycles, 100 us bins; censored = no command by the deadline)

- RC3-2500: 700-799: 284; 800-899: 572; 900-999: 809; 1000-1099: 924; 1100-1199: 2605; 1200-1299: 1150; 1300-1399: 2013; 1400-1499: 265; 1500-1599: 150; 1600-1699: 412; 1700-1799: 136; 1800-1899: 297; 1900-1999: 17; 2000-2099: 3; 2100-2199: 1; 2200-2299: 64; 2300-2399: 58; 2400-2499: 110; 2500-2599: 133; 2600-2699: 397; 2700-2799: 104; 2800-2899: 324; 2900-2999: 7; 3000-3099: 3; 3200-3299: 49; 3300-3399: 88; 3400-3499: 110; 3500-3599: 132; 3600-3699: 326; 3700-3799: 157; 3800-3899: 259; 3900-3999: 31; 4000-4099: 1; 4100-4199: 1; 4200-4299: 3; 4300-4399: 3; 4400-4499: 2; censored: 0
