# A7c (c): periodicity of stalls

```
DEFINITIONS (A7c; implemented exactly as stated)
- Timestamp base: CLOCK_MONOTONIC of the QNX guest, in ns, as written by wlat_probe in one process per
  trial: B writes from <trial>.b.csv (before_ns = w_start, after_ns = w_end), A fsyncs from <trial>.a.csv
  (fsync_start_ns = fs_start, fsync_end_ns = fs_end). All times of one trial share that base.
- B write duration = w_end - w_start. "Slow write" = duration > 1 ms (> 1 000 000 ns).
- Overlap: an A fsync [fs_start, fs_end] and a B write [w_start, w_end] overlap iff
  max(fs_start, w_start) < min(fs_end, w_end); overlap length = that difference. W-idle has no A fsyncs
  (overlap N/A).
- Ratio (per fsync with >= 1 overlapping B write) = (longest overlapping B-write duration) /
  (fs_end - fs_start).
- First write = write index 0 of a trial; "time since first write" = w_start - w_start(index 0).
- Percentiles: nearest-rank, rank = ceil(p * n / 100) on integer ns, clamped to [1, n]; n is stated with
  every percentile. Pooled = over all writes of that condition across its three trials (not per-trial
  averages). The ORIGINAL pooled figures (all writes) are reported next to the first-write-excluded ones.
- Stall (task c): a B write with duration > 10 ms (the threshold of the earlier A7 interval count), and,
  separately, every write > 1 ms. Interval = w_start difference between consecutive stalls of one trial.
- Evidence class: E-Q (measured in the guest; this script only re-analyses the stored series).
- Observations only: a finite sample is not a bound; nothing here says that any rollback DECISION
  write is safe.
```

Source: `results/raw/a7/full` (72 files verified against `results/raw/a7/wlat/manifest.csv`), analysed by `scripts/wlat-outliers.py`.


## W-idle

Stalls: every write > 1 ms (no A fsync in this condition).

| trial | writes > 10 ms: ms since first write [duration ms] | intervals between them (s) | writes > 1 ms (count) |
|---|---|---|---|
| W-idle-t1 | 3951.9 [45.7], 13954.0 [43.8], 23951.9 [45.9], 37480.0 [50.9], 40950.0 [44.0], 43951.9 [45.3], 57542.2 [52.8] | 10.00, 10.00, 13.53, 3.47, 3.00, 13.59 | 12 |
| W-idle-t2 | 7109.9 [39.8], 33781.9 [50.4], 43833.9 [52.3], 53887.9 [51.9] | 26.67, 10.05, 10.05 | 8 |
| W-idle-t3 | 10143.9 [53.3], 20199.9 [50.8], 30251.9 [51.6], 40305.9 [50.1], 50357.9 [50.6] | 10.06, 10.05, 10.05, 10.05 | 7 |

W-idle > 1 ms writes not above 10 ms (ms since first write [duration ms]): t1 7451.9 [7.36], t1 14450.1 [2.23], t1 17462.0 [5.98], t1 27469.9 [7.43], t1 47532.0 [9.44], t2 3755.9 [6.15], t2 13763.9 [6.73], t2 23771.9 [7.21], t2 40109.9 [1.15], t3 133.9 [8.61], t3 3302.1 [1.11]

## W-fsync

Stalls: slow writes (> 1 ms) that overlap no A fsync.

| trial | writes > 10 ms: ms since first write [duration ms] | intervals between them (s) | writes > 1 ms (count) |
|---|---|---|---|
| W-fsync-t1 | none | - | 0 |
| W-fsync-t2 | none | - | 0 |
| W-fsync-t3 | none | - | 0 |

## W-fsync-dirty

Stalls: slow writes (> 1 ms) that overlap no A fsync.

| trial | writes > 10 ms: ms since first write [duration ms] | intervals between them (s) | writes > 1 ms (count) |
|---|---|---|---|
| W-fsync-dirty-t1 | none | - | 0 |
| W-fsync-dirty-t2 | none | - | 0 |
| W-fsync-dirty-t3 | none | - | 0 |

## Interval count (W-idle, writes > 10 ms)

intervals: 13; in 10.0–10.06 s: 8; others: 3.00, 3.47, 13.53, 13.59, 26.67

No causal claim is made (the A6 `/data` row records the fs-qnx6 default 10 s snapshot timer; it is not shown to be the cause).
