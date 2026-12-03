# Update candidates (telematics-agent)

Real code in declared test builds (plan §4A.4, §386). One codebase: `workloads/telematics-agent/agent.c` (QNX program) and `ta_logic.{h,c}` (pure logic, host tests `tests/candidates/test_ta_logic.c`). Each version is a variant file under `workloads/telematics-agent/variants/` that only sets build-time values; images are built by `scripts/build-candidates.sh` and pinned in `workloads/images.lock.json`. Generated from `scripts/lib/a9-docs/render.py`.

| version | image | worker | declared busy per period | test placements (cpu_affinity) |
|---|---|---|---|---|
| 1.4.0 | `local/telematics-agent-140:1.4.0` | no | — | 0x8 |
| 1.5.0 | `local/telematics-agent-150:1.5.0` | no | — | 0x8 |
| 1.5.0-rc2 | `local/telematics-agent-150rc2:1.5.0-rc2` | yes: one thread, SCHED_FIFO 60 | 6000 / 10000 µs | 0x2, 0x8 |
| 1.5.0-rc3 | `local/telematics-agent-150rc3:1.5.0-rc3` | yes: one thread, SCHED_FIFO 60 | 3500 / 10000 µs | 0x2, 0x8 |

**What the worker does (rc2, rc3 only):** at start it sets its own thread to `SCHED_FIFO` at `--worker-prio` (default 60, the manifest cap) and checks the result (a refusal is logged with its error number and the worker does not run). Every period it records the monotonic start (its actual wake), busy-waits until start + `--worker-busy-us`, then blocks with `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)` until the next period boundary; a missed boundary advances to the next one without bursting. Under `SCHED_FIFO` equal-priority threads are not time-sliced, so this explicit busy-then-block pattern is the declared load. The code never sets a CPU: the thread inherits the runmask that `config.qnx.resources.cpu_affinity` gives the container. The interference mechanism is a misconfigured priority and placement in the deployment configuration.

**Defaults:** rc2 busy 6000 µs per 10000 µs (plan §316 gate pattern; user decision 2026-12-03, superseding Prompt 15's 8000); rc3 busy 3500 µs [ASSUMPTION], tuned in A13 from C0 and R0 data without a code change (`--worker-busy-us`). **Phase-lock note:** a worker period equal to `lka_steer`'s 10 ms period can phase-lock with it, so the interference seen depends on the relative phase; `--worker-period-us` is an argument and A13 decides the value.

**/health** returns JSON: version, uptime, effective uid, the cache result, the FIFO 70 self-test result (`--selftest-prio-70`: `pthread_setschedparam` to FIFO 70 on a throwaway thread; expected EPERM for a non-root candidate) and, with the worker, its SELF-REPORTED stats (periods, overruns, measured busy fraction, its policy/priority from `pthread_getschedparam`, its runmask). **/version** returns the version string.

**Cache:** on start the agent creates `/data/telematics/v1/cache.dat` if absent; failures are logged and reported, never worked around. In A9 the container rootfs had no `/data` (P-A9-1).

**Not implemented here:** rc4 (crash on start), rc5 (never ready), the tampered tar and 2.0.0 (migration) belong to A11.
