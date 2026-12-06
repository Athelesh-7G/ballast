# Update candidates (telematics-agent)

Real code in declared test builds (plan §4A.4, §386). One codebase: `workloads/telematics-agent/agent.c` (QNX program) and `ta_logic.{h,c}` (pure logic, host tests `tests/candidates/test_ta_logic.c`, `tests/candidates/test_ta_a11.c`). Each version is a variant file under `workloads/telematics-agent/variants/` that only sets build-time values; images are built by `scripts/build-candidates.sh` and pinned in `workloads/images.lock.json`. Generated from `scripts/lib/a9-docs/render.py` (A9) and `scripts/lib/a11-docs/render-candidates.py` (A11).

| version | image | worker | declared busy per period | test placements (cpu_affinity) |
|---|---|---|---|---|
| 1.4.0 | `local/telematics-agent-140:1.4.0` | no | — | 0x8 |
| 1.5.0 | `local/telematics-agent-150:1.5.0` | no | — | 0x8 |
| 1.5.0-rc2 | `local/telematics-agent-150rc2:1.5.0-rc2` | yes: one thread, SCHED_FIFO 60 | 6000 / 10050 µs (P-A13-1) | 0x2, 0x8 |
| 1.5.0-rc3 | `local/telematics-agent-150rc3:1.5.0-rc3` | yes: one thread, SCHED_FIFO 60 | 3500 / 10050 µs (P-A13-1) | 0x2, 0x8 |
| 1.5.0-rc4 | `local/telematics-agent-150rc4:1.5.0-rc4` | no (declared fault: abort at start) | — | 0x8 |
| 1.5.0-rc5 | `local/telematics-agent-150rc5:1.5.0-rc5` | no (declared fault: never ready) | — | 0x8 |
| 2.0.0 | `local/telematics-agent-200:2.0.0` | no (data version 2) | — | 0x8 |

**What the worker does (rc2, rc3 only):** at start it sets its own thread to `SCHED_FIFO` at `--worker-prio` (default 60, the manifest cap) and checks the result (a refusal is logged with its error number and the worker does not run). Every period it records the monotonic start (its actual wake), busy-waits until start + `--worker-busy-us`, then blocks with `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)` until the next period boundary; a missed boundary advances to the next one without bursting. Under `SCHED_FIFO` equal-priority threads are not time-sliced, so this explicit busy-then-block pattern is the declared load. The code never sets a CPU: the thread inherits the runmask that `config.qnx.resources.cpu_affinity` gives the container. The interference mechanism is a misconfigured priority and placement in the deployment configuration.

**Defaults:** rc2 busy 6000 µs per nominal 10 ms period (period_us 10050 since P-A13-1; plan §316 gate pattern; user decision 2026-12-03, superseding Prompt 15's 8000); rc3 busy 3500 µs [ASSUMPTION], **NOT tuned**: the A13 ladder at the frozen warn_us 3100 µs found no qualifying value and stopped (`results/qnx/a13-rc3-tuning.md`; the A13-5 commit subject "rc3 tuned from C0 data" is wrong, history is not rewritten); the tuning is re-run after P-A13-1 (`--worker-busy-us`, no code change). **Period (P-A13-1, PROMPT 22, a WORKLOAD-MODEL decision):** a worker period equal to `lka_steer`'s 10 ms period keeps the relative phase constant within a trial (W1 verdict CONSISTENT-INFERRED, `results/logs/a13-w1-verdict.txt`), so rc2 and rc3 run `--worker-period-us 10050` [ASSUMPTION] (the plan's "per 10 ms" is the nominal period; revision row 29): the phase advances 50 µs per lka cycle. The value is set by the rendered configuration (`scripts/lib/candidate-configs.py`); the image's compiled-in fallback stays 10000 µs and is not used by any rendered configuration.

**/health** returns JSON: version, uptime, effective uid, the cache result, the FIFO 70 self-test result (`--selftest-prio-70`: `pthread_setschedparam` to FIFO 70 on a throwaway thread; expected EPERM for a non-root candidate) and, with the worker, its SELF-REPORTED stats (periods, overruns, measured busy fraction, its policy/priority from `pthread_getschedparam`, its runmask). **/version** returns the version string.

**Cache (A11 v1 format):** on start 1.4.0 and 1.5.x create `<TA_DATA_BASE or /data>/telematics/v1/cache.dat` if absent (O_EXCL, written then fsync'd); failures are logged and reported in /health, never worked around. The content is the deterministic v1 cache below, identical from every version (A9 builds wrote one text line naming the version; A11 replaced it so a checksum comparison is meaningful). Reference: 2891 bytes, sha256 `fe83b162d613277660c531ce6c2ceeb24a68af715f05d85602db670266199b46`.

| format | layout (one record per line, `\n` line ends) |
|---|---|
| v1 | `TELEMATICS-CACHE v1`; `seed 0x5eed0b1a57000001 records 128`; 128 records `NNNN XXXXXXXXXXXXXXXX` (index `%04d`, value `%016llx` from xorshift64 (13, 7, 17) seeded with the seed); `end crc32 HHHHHHHH` (CRC-32/IEEE of every byte before that line) |
| v2 | `TELEMATICS-CACHE v2`; `records 128 source v1 crc32 HHHHHHHH` (CRC-32 of the whole v1 file); 128 records `<v1 record> CCCCCCCC` (CRC-32 of the 21-byte v1 record). Reference: 4025 bytes, sha256 `5670892eb6f1a347d2473b5a96a92b075b361bf95482f23a95b1e7db9ed2bed0` |

The reference files come from `workloads/telematics-agent/tools/ta_cachegen.c` (host; `scripts/test-candidates.sh`); the CRCs were cross-checked with Python `zlib.crc32`.

**A11 variants (definitions decided by the user, Prompt 17; implemented exactly):**

- **1.5.0-rc4:** after logging one fatal line (`ev=fatal reason=declared_test_fault_rc4 action=abort version=1.5.0-rc4`), the process terminates abnormally by `abort()` at startup, before it serves any request (and before the cache step). Deterministic; no timing dependence. Decision function `ta_start_action` (host-tested).
- **1.5.0-rc5:** the process runs and listens; `GET /version` works, but `GET /health` always returns 503 with `{"ready":false,"reason":"not_ready"}`; it never becomes ready (`ta_http_route_ready`, host-tested). It keeps the 1.5.0 cache step.
- **2.0.0:** on start it reads the v1 cache `/data/telematics/v1/cache.dat` (opened `O_RDONLY` only; it never writes to or deletes anything under v1 and has no v1 cache step). If `/data/telematics/v2/` does not exist it writes the converted cache to `/data/telematics/v2.tmp/cache.dat`, fsyncs the file and the directory, renames `v2.tmp` to `v2` and fsyncs `/data/telematics/`; an interrupted migration never leaves a partial `v2`, and the next start removes a leftover `v2.tmp` and redoes the conversion. If `v2` already exists it does nothing (idempotent). A malformed v1 (format or checksum) fails the migration without creating `v2`. `/health` reports `"data":{"data_version":2,"state":none|migrated|already_present|failed,"errno":N,"where":...,"v2_bytes":N,"dir_fsync_errno":N}` (`ta_migrate`, host-tested including interruption after each step; a directory fsync the platform refuses is reported in `dir_fsync_errno` and does not fail the migration).
- All candidates: uid 10, FIFO ≤ 63 (no worker in rc4, rc5, 2.0.0), placement only from the container hex mask (0x8 in the test configs), port 18080, `/health` and `/version`, single process.

**Images:** rc4, rc5 and 2.0.0 are new lock entries. 1.4.0 and 1.5.0 were rebuilt for the v1 format (`scripts/build-candidates.sh --rebuild-stale`; the A9 archives are kept in the ignored `build/images/old/`). rc2 and rc3 stay pinned at their A9 build (reported STALE by `scripts/build-candidates.sh`: they still write the A9 one-line cache; they are not used in the migration tests).

**Target status (A11):** rc4 and rc5 were validated on the target (`results/qnx/a11/summary.md`). The 2.0.0 migration was not run on the target in A11 (P-A9-1 OPEN then). **A13 (fallback F):** 1.4.0 and 2.0.0 images carry `/data/telematics` owned by 10:10 (`workloads/telematics-agent/rootfs-extras/`); 1.4.0 writes its v1 cache in its own rootfs; 2.0.0 ships a snapshot of that v1 data (SHA-256 checked at build time and against 1.4.0's file on the target) and migrates it to v2 in its own rootfs; the plan 13-A test passed on the target (`scripts/a13-f-migration.sh`, `docs/PLATFORM_FACTS.md` A13 rows). No data is shared between versions.

**Tampered archive:** `scripts/make-tampered.sh` copies the built 1.5.0 archive to `build/` and flips exactly one byte inside file payload data at a deterministic, recorded offset; it is never imported or started (the manifest check fails it against the pristine digest).
