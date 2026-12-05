# A13 Task 6: pilot block 1 (plan §10.2 protocol, P-A12-1 pilot scale)

PROMPT 20 (Rev 2), Step A13 Task 6. **Status: NOT RUN.** No timing result exists in this file.

## Why

Block 1 needs VALID TIMING-READY trials and a frozen warn_us (D-6). Neither exists: both A12 C0 validation trials
were INVALID because the host's thermal_throttle counters increased, the second one after the pre-trial cool-down
gate had passed (`results/qnx/a12-validation.md`). The user's instruction after that trial was to stop timing and
report: no retry loop and no rule change. Block 1 was therefore not started.

## What is ready (committed, tested on the host, smoke-run on the target)

- Runner `scripts/run-conditions.sh` (+ `scripts/target/cond-trial.sh`, `config/a13.json`). It checks TIMING-READY and
  the performance profile per block, binary SHA256SUMS, image verify-only and a clean target. Per trial it runs the
  thermal gate, start/end snapshots, the throttle check, placement readback and sha-checked fetches, and stops at the
  first INVALID trial. It ran end to end twice in A12 (both trials functionally complete, INVALID by throttle).
- `scripts/summarize.py`: nearest-rank statistics over ALL cycles with a fresh-only line, late/warn counts with
  denominators, trial as the unit, the PILOT label below 30 trials, and the D-4 rule. 38 host checks
  (`tests/scripts/test_summarize.py`, written first: `results/logs/a13-summarize-red.txt` →
  `results/logs/a13-summarize-green.txt`). On the target data it refuses the INVALID trial ("no valid trial", exit 1,
  `results/logs/a13-summarize-smoke-invalid.txt`).

## Planned block 1 (seed fixed now, before any data)

Seed 20261206 **[ASSUMPTION]** (chosen now; recorded before any block-1 data exists). Conditions C0, C1, C2, C3,
R0-cpu3, 2 trials each = 10 trials. Order from `scripts/run-conditions.sh --seed 20261206 --block 1
--trials-per-condition 2 --conditions C0,C1,C2,C3,R0-cpu3 --plan-only`:

```
# order (seed 20261206, block 1, random.Random("20261206:1").shuffle): R0-cpu3 C0 C3 C2 C0 C1 C1 R0-cpu3 C2 C3
```

Then: D-6 freeze from all VALID C0 cycles (`scripts/summarize.py`), then the rc3 ladder (`results/qnx/a13-rc3-tuning.md`),
then blocks 2-3 (`results/logs/a13-blocks-2-3-commands.txt`).
