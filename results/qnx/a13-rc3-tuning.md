# A13 Task 4: rc2/rc3 on the final harness, rc3 tuning from C0 data

PROMPT 20 (Rev 2), Step A13 Task 4. Evidence class: **E-Q** (QNX 8.0.5 in QEMU/KVM, emulated system), functional
only. **No timing result in this file.**

## Status

| Part | Result |
|---|---|
| rc2/rc3 rebuilt on the final harness, lock updated, target images replaced and verified | **DONE** |
| /health, /version, placement (masks 0x2 and 0x8), worker SCHED_FIFO 60, uid 10, PROCMGR_AID_PRIORITY recheck | **DONE, all PASS** |
| D-6 warn_us freeze | **NOT DONE**: D-6 needs the pooled TIMING-READY C0 cycles (the TASK 3(a) run plus the block 1 C0 trials); no VALID C0 trial exists (`results/qnx/a12-validation.md`: both C0 trials INVALID by thermal throttling). `results/qnx/a13-warn-us.md` is deliberately **not** created, so that no file looks like a frozen value. |
| rc3 ladder (busy_us 2500/3000/3500/4000, 2 trials each) and 2 confirmation trials | **NOT RUN** (needs warn_us and valid trials) |
| rc3 rebuilt with the final busy_us default | **NOT DONE**: rc3 keeps its current default (3500 µs **[ASSUMPTION]**, `workloads/telematics-agent/variants/v150rc3.c`) |

## Rebuilt images (from `workloads/images.lock.json`)

| image | ref | image_id | archive_sha256 | source_commit | built_at |
|---|---|---|---|---|---|
| telematics-agent-150rc2 | `local/telematics-agent-150rc2:1.5.0-rc2` | `sha256:1f6317fea14e6ffe6c13796c5fd4ec9dd85c56dc7d073c405febe80a71027ce6` | `74fc3b5651feb38cdebd24478964bb90b6167b30efd36181dd6240b2128ff4fc` | `c10c84a886b0` | 2026-12-06T00:20:28+05:30 |
| telematics-agent-150rc3 | `local/telematics-agent-150rc3:1.5.0-rc3` | `sha256:453d347ddb635cf9c69ac3294d996cbf951ce420e1619f009a667614b72526cb` | `d6ce9d2db13a8d02918075a0a9dbc7ecc39d37ff374dc1109d14f2820f35d68b` | `c10c84a886b0` | 2026-12-06T00:20:29+05:30 |

Commands: `scripts/build-candidates.sh --rebuild-stale telematics-agent-150rc2 telematics-agent-150rc3`
(`results/logs/a13-candidates-rebuild-20261206T002028.txt`, per-image build logs
`results/logs/build-container-telematics-agent-150rc{2,3}-20261206-00202{8,9}.txt`); the stale target images were
removed by reference and the new ones imported, then `scripts/import-images.sh --verify-only --all` exit 0
(`results/logs/a13-candidates-import-20261206T002042.txt`).

## In-container functional check

`scripts/a13-cand-check.sh 150rc2 0x2 0x8` and `scripts/a13-cand-check.sh 150rc3 0x2 0x8`: every check PASS for both
masks (`results/logs/a13-cand-check-150rc2-20261206T002129.txt`, `results/logs/a13-cand-check-150rc3-20261206T002142.txt`):
container start → Running; the worker's own readback `setsched_fifo_prio=60 rc=0 (EOK) readback policy=1 prio=60
runmask=<mask>`; all threads uid 10; `/health` HTTP 200; `/version` = variant tag; the in-container selftest of
priority 70 is refused for uid 10 (PROCMGR_AID_PRIORITY not held, plan §5.2); no process left after stop.
An earlier rc2 check run (`…-20261206T002111`) failed only because of a bug in the check script (it looked for a
"ready" key that /health does not have); the script was fixed (HTTP 200 = readiness) and that log is not committed.

## To resume (once valid trials are possible)

1. D-6: `warn_us = max(1.25 × pooled C0 p99.9, 1.1 × pooled C0 max)` rounded up to the next 100 µs, < 5000 µs, from
   `scripts/summarize.py` over all TIMING-READY C0 trials; write `results/qnx/a13-warn-us.md` and record its sha256.
2. Ladder `scripts/run-conditions.sh … --conditions RC3-2500,RC3-3000,RC3-3500,RC3-4000 --trials-per-condition 2`,
   choose the smallest busy_us with ≥ 1 warning per trial and zero misses, confirm in 2 more trials, rebuild rc3.
