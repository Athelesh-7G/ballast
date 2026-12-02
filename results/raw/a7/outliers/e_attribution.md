# A7c (e): mechanism attribution of every B write > 1 ms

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


| condition | writes > 1 ms | overlap an A fsync | first write of a trial | no fsync in the condition (W-idle) | non-overlapping in an fsync condition | worst (µs), category |
|---|---|---|---|---|---|---|
| W-idle | 27 | 0 | 0 | 27 | 0 | 53262.6 (t3 index 5072, W-idle) |
| W-fsync | 1800 | 1800 | 0 | 0 | 0 | 53946.9 (t2 index 1, overlaps fsync 0) |
| W-fsync-dirty | 1800 | 1800 | 0 | 0 | 0 | 12935.1 (t2 index 19551, overlaps fsync 391) |
| W-shm | 0 | 0 | 0 | 0 | 0 | - |

## Observations (from the data only; a finite sample is not a bound; nothing here says a DECISION write is safe)

1. Fsync overlap: every B write > 1 ms in W-fsync and W-fsync-dirty (1800 and 1800 writes) overlaps an A fsync, and each of the 1800 fsyncs per condition has exactly one such write (task d); in W-shm (B on `/dev/shmem`, A still fsyncing `/data`) no B write exceeds 1 ms.
2. First write of a trial: no first write exceeds 1 ms (largest first write 70.0 µs over the 12 trials); excluding the first write of each trial changes no per-condition worst value and changes a pooled p99 by at most 1.7 µs (task b). The first-write mechanism explains none of the slow writes.
3. The worst W-fsync write, 53946.9 µs, is write index 1 of W-fsync-t2 and overlaps fsync 0 of that trial, which lasted 55807.5 µs; it is the fsync-overlap mechanism, not a first-write effect. In 5 of 9 fsync trials the longest fsync of the trial is fsync 0 (W-fsync-t2, W-fsync-dirty-t1, W-fsync-dirty-t3, W-shm-t2, W-shm-t3).
4. No-fsync condition: W-idle has 27 writes > 1 ms (16 of them > 10 ms) with no A fsync in the process; the intervals between the > 10 ms writes are listed in c_periodicity.md (most at 10.0–10.06 s, the others irregular).
5. Non-overlapping slow writes in the fsync conditions: none (task c), so no periodic-stall write was observed outside an fsync while A was fsyncing every 100 ms. A stall that coincided with an fsync would be classified here as fsync overlap; the two mechanisms cannot be separated for such a write.

Unexplained, `[UNVERIFIED]`: the cause of the W-idle stalls (consistent with, not shown to be, the fs-qnx6 10 s snapshot); why the longest fsync of a trial is often its first; why exactly one overlapping write per fsync blocks for most of the fsync (ratio p50 in d_fsync_relation.md) while the others do not; whether `/data` reads, `open()` or `exec` stall the same way.
