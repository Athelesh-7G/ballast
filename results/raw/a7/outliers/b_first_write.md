# A7c (b): first write of each trial vs the rest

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


| trial | first write (index 0) µs | max of the remaining writes µs | index of that max | writes |
|---|---|---|---|---|
| W-idle-t1 | 51.9 | 52793.3 | 28771 | 30000 |
| W-idle-t2 | 43.5 | 52266.2 | 21917 | 30000 |
| W-idle-t3 | 67.9 | 53262.6 | 5072 | 30000 |
| W-fsync-t1 | 70.0 | 9532.6 | 28151 | 30000 |
| W-fsync-t2 | 52.8 | 53946.9 | 1 | 30000 |
| W-fsync-t3 | 40.9 | 12331.6 | 6551 | 30000 |
| W-fsync-dirty-t1 | 68.8 | 9548.8 | 1 | 30000 |
| W-fsync-dirty-t2 | 49.3 | 12935.1 | 19551 | 30000 |
| W-fsync-dirty-t3 | 50.6 | 11197.2 | 1 | 30000 |
| W-shm-t1 | 58.7 | 330.9 | 12123 | 30000 |
| W-shm-t2 | 39.9 | 151.7 | 3460 | 30000 |
| W-shm-t3 | 23.5 | 108.6 | 23312 | 30000 |

Per condition, pooled over the three trials (µs; nearest-rank):

| condition | worst, all writes | worst, first write of each trial excluded | pooled p99, all writes | pooled p99, first writes excluded | p50 all / excluded |
|---|---|---|---|---|---|
| W-idle | 53262.6 (n=90000) | 53262.6 (n=89997) | 58.9 (n=90000) | 58.9 (n=89997) | 15.3 / 15.3 |
| W-fsync | 53946.9 (n=90000) | 53946.9 (n=89997) | 6111.4 (n=90000) | 6113.1 (n=89997) | 15.2 / 15.2 |
| W-fsync-dirty | 12935.1 (n=90000) | 12935.1 (n=89997) | 5790.1 (n=90000) | 5790.5 (n=89997) | 15.1 / 15.1 |
| W-shm | 330.9 (n=90000) | 330.9 (n=89997) | 30.9 (n=90000) | 30.9 (n=89997) | 11.7 / 11.7 |
