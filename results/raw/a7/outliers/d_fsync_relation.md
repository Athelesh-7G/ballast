# A7c (d): fsync relation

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


| condition | fsyncs | with 0 overlapping B writes | with >= 1 | of those, exactly one B write > 1 ms | ... none > 1 ms | ... two or more > 1 ms | ratio p50 | ratio p95 | ratio max | n (ratio) | fsync duration p50 / max µs |
|---|---|---|---|---|---|---|---|---|---|---|---|
| W-fsync | 1800 | 0 | 1800 | 1800 (100.0%) | 0 | 0 | 0.766 | 0.797 | 0.967 | 1800 | 7984.0 / 55807.5 |
| W-fsync-dirty | 1800 | 0 | 1800 | 1800 (100.0%) | 0 | 0 | 0.772 | 0.831 | 0.895 | 1800 | 7475.5 / 14450.3 |
| W-shm | 1800 | 0 | 1800 | 0 (0.0%) | 1800 | 0 | 0.002 | 0.004 | 0.023 | 1800 | 7559.3 / 55660.7 |

Per trial:

| trial | fsyncs | with >= 1 overlapping | exactly one > 1 ms | longest fsync µs (index) |
|---|---|---|---|---|
| W-fsync-t1 | 600 | 600 | 600 | 11430.2 (563) |
| W-fsync-t2 | 600 | 600 | 600 | 55807.5 (0) |
| W-fsync-t3 | 600 | 600 | 600 | 14355.0 (131) |
| W-fsync-dirty-t1 | 600 | 600 | 600 | 11293.8 (0) |
| W-fsync-dirty-t2 | 600 | 600 | 600 | 14450.3 (391) |
| W-fsync-dirty-t3 | 600 | 600 | 600 | 12981.7 (0) |
| W-shm-t1 | 600 | 600 | 0 | 10645.7 (342) |
| W-shm-t2 | 600 | 600 | 0 | 55660.7 (0) |
| W-shm-t3 | 600 | 600 | 0 | 13080.6 (0) |
