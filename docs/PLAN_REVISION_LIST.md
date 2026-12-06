# Plan revision list (input to the A16 plan revision)

Every deviation and proposal that the user has ACCEPTED since plan v13.9 (sha256 `798d17dc…`), which the next plan revision has to absorb, with its source. Accepted proposals in `docs/PLAN_CHANGE_PROPOSALS.md` override the plan until A16 (standing rule). Claude never edits the plan; the planner applies this list. Started in A11 (Prompt 17 Task 9.1); updated by later steps.

## Already absorbed (no action)

- P-A6-1 to P-A6-4: accepted 2026-11-27 "to be applied … in v13.3".
- P-A7-2, P-A7-3, P-A7-4: decision lines say "ACCEPTED (plan v13.9)"; P-A7-4's measurement obligations stay OPEN until A13/E.
- P-A7-1: option (b), the QNX-documented `dynamic-sdp` layout, decided 2026-12-02. Whether v13.9 states it is not recorded in the proposals file: **check at A16**.

## Accepted, to be applied

| # | item | plan section | accepted change | source |
|---|---|---|---|---|
| 1 | P-A8-1 e2e definition | §4A.1 ("received by `actuator_gw` − release") | `e2e_us = visible_us − release_us` (publication); `rx_delay_us` reported beside it; the supervisor's evidence layer uses the same definition; A9 metric correction (earlier e2e-max statements) | user 2026-12-03 (a); A9 review 2026-12-03 |
| 2 | P-A8-2 harness runs as root | §5.2 actor table | `lka_steer`, `actuator_gw`, `vehicle_plant`, `vmode` run as root for A8–A13; every public description must say so | user 2026-12-03 (a) |
| 3 | P-A8-3 plant remainder step | §4A.3 | one explicit-Euler remainder step; plant wake 1 ms | user 2026-12-03 (a) |
| 4 | P-A8-4 fixed-priority pulse channels | §5.2 thread table | a thread with a plan-fixed priority that receives pulses needs a fixed-priority channel (obligation in `docs/STEP_A_INVENTORY.md`) | user 2026-12-03 (a) |
| 5 | P-A8-5 PARKED semantics | §13 A ("In PARKED, v = 0 and LKA is inactive") | plant applies v = 0 (state freezes); `lka_steer` keeps cycling and commands δ = 0 with the "inactive" flag; `actuator_gw` keeps judging freshness (its `fn_state` stays ACTIVE; A11 Task 7 OBSERVED) | user 2026-12-03 (a) |
| 6 | P-A8-7 LKA 0-warning budget | §4A.1 budget | ACCEPTED (final): options (c) + (f), remove the cause through the platform configuration of P-A8-9; warnings are not redefined. Obligation (A9 review): A12 pre-registered comparison of `lka_steer` with `ballast-telemetry` on and off | A8f decision 2026-12-03 (Prompt 15); A9 review (Prompt 16) |
| 7 | P-A8-9 keep-hot spinners | §5.2 placement, §10 protocol, §4A.1 | `spinhot` FIFO 1 on guest CPUs 1, 2, 3, never on CPU 0, as validated in A8e. Obligation (A9 review): thermal idle-delta check | A8f decision 2026-12-03 (Prompt 15); A9 review (Prompt 16) |
| 8 | P-A9-2 image names | §3.4 example `local/telemetry:1.5.0` | `local/telematics-agent-<variant>:<version>` (the lock is keyed by name) | user 2026-12-03 (Prompt 16) |
| 9 | P-A10-1 telemetry rings | §4A.6 ("reads shared memory") | producer record rings (`bv_tring`) in `lka_steer`, `actuator_gw`, `vehicle_plant`, `mirror_ctl`, published after the record store; `ballast-telemetry` reads them read-only with private cursors | user 2026-12-03 |
| 10 | readiness port | §3.4 example (8080) | 18080, the port the agent listens on | A10 review decision 2026-12-04 (Prompt 17) |
| 11 | service name | §3.4 example (`telemetry`) | `telematics-agent` (with item 8) | A10 review decision 2026-12-04 |
| 12 | profile units | plan states ms | µs in `config/functions.json` | A10 review decision 2026-12-04 |
| 13 | rc2/rc3 vehicle modes | §277 | rc2 and rc3 manifests allow PARKED and DRIVE `[ASSUMPTION]` (scenario 12 runs while driving) | A10 review decision 2026-12-04 |
| 14 | `mirror_ctl` model constants | §5.1 | compiled to equal the `config/functions.json` values | A10 review decision 2026-12-04 |
| 15 | multi-CPU placement | §511, §3.4 | the manifest check refuses multi-CPU lists (a mask such as 0xa is not a known cluster mask) | A10 review decision 2026-12-04 |
| 16 | allowed candidate CPUs | §5.2, §3.4 CHECK | one system-level set {1, 3} read from `config/functions.json`; CHECK rejects CPU 0 and CPU 2 for every normal manifest; the steering manifest deliberately places rc2 on CPU 1 | A10 review decision 2026-12-04; applied in A11 Task 2.1 |
| 17 | plant publication point | §4A.6 / P-A10-1 | `vehicle_plant` publishes after its skip decision, so publication cannot influence its own `skipped_wakes` | A10 review decision 2026-12-04; applied in A11 Task 2.2 |
| 18 | `mirror_ctl` status | §5.1, §483 | `mirror_ctl` publishes its timing + heartbeat status through the seqlock mechanism `lka_steer` uses (appended region section, layout version 2); evidence source for F-05b | A10 review decision 2026-12-04 (amendments 1, 2); applied in A11 Task 2.4 |
| 19 | rc4 definition | §4A.4 (rc4 "crash on start") | after logging one fatal line, the process terminates abnormally by `abort()` at startup, before it serves any request; deterministic, no timing dependence | user, Prompt 17 (A11 variable definitions) |
| 20 | rc5 definition | §4A.4 (rc5 "never ready") | the process runs and listens, `GET /version` works, `GET /health` always returns 503 with `{"ready":false,"reason":"not_ready"}`; it never becomes ready | user, Prompt 17 |
| 21 | 2.0.0 definition | §4A.4, §384 | reads `/data/telematics/v1/` (read-only use); if `/data/telematics/v2/` is absent, writes the converted cache to `v2.tmp/`, fsyncs it, renames it to `v2` (an interruption never leaves a partial v2; a restart redoes it); if v2 exists it does nothing; deterministic documented format (v1 records with a format header and per-record checksum, `docs/CANDIDATES.md`); never writes to or deletes anything under v1; `/health` reports the data version and migration state (none / migrated / already_present / failed with errno) | user, Prompt 17 |
| 22 | v1 cache content | §4A.4 | 1.4.0 and 1.5.x write a non-trivial deterministic v1 cache (fixed seed, a few KiB, documented) so a checksum comparison is meaningful | user, Prompt 17 |
| 23 | Q-42 candidate evidence epoch | §6.3 P63-07 | SPEC T-16/T-17 clarify plan 6.3 P63-07: candidate evidence collection starts at VALIDATE entry (epoch); a candidate-scoped sample counts only if taken at or after VALIDATE entry (SPEC T-81, §9.2) | user, PROMPT 19-B (Q-42 decided: A + timestamp guard) |
| 24 | F-21 protected-heartbeat window | §9.2 F-21 | for a protected function's heartbeat that never publishes, the F-21 window reads [max(t_sub + reaction, VALIDATE entry), +5 ms] (`t_sub` = supervisor start, SPEC §9.2, Q-3; a protected-evidence outcome exists only from VALIDATE on); a clarification, no behaviour change; a CHECK precondition (P-B2-1 (b)) is deferred to step D | user, PROMPT 19-D (SPEC_QUESTIONS Q-43, P-B2-1 (a)) |
| 25 | P-A11-1 vehicle mode in the telemetry stream | §4A.6 records | option (b): `ballast-telemetry` emits a separate `vehicle_mode` record (mode, mode_seq, plant_ts_us, observed_us) when it reads a new `mode_seq` from the plant section; read-only; one new record kind; the plant record is unchanged | user, PROMPT 20 Rev 2 D-1 |
| 26 | P-A12-1 pilot-scale execution | §10.2, §13 Step A exit | Step A exit: C0-C3 automated per 10.2, pilot-scale executed; 30-trial campaign in Step F (3 blocks × 2 trials per condition, C0, C1, C2, C3, R0-cpu3; R0-cpu1 = C2 reused; PILOT label, no confidence intervals) | user, PROMPT 20 Rev 2 D-2 |
| 27 | P-A9-1 candidate data (fallback F) | §4A.4, §384, §13-A, scenario 13 | the 1.4.0 → 2.0.0 data migration happens inside 2.0.0's own container rootfs on a build-time snapshot of 1.4.0's v1 data (same SHA-256 as 1.4.0 writes); 1.4.0 keeps its own data in its own rootfs; no shared data directory (no writable shared directory exists on the target: same-path mounts ELOOP, `/dev/shmem` dirs ENOSYS); "1.4.0's data directory verified unchanged" is a root-side SHA-256 check of 1.4.0's rootfs | user, PROMPT 20 Rev 2 D-3 + P-A9-1 probe decision |
| 28 | P-A12-2 host turbo OFF for timing runs | §10.2 environment, §10.3 reference values | host `intel_pstate/no_turbo` = 1 is a documented, enforced precondition of every timing run (a controlled host operating-point change addressing the observed package throttling; the cause is a SUPPORTED INFERENCE); throttle rule unchanged; results tagged "host turbo OFF"; the §10.3 reference values and earlier turbo-on absolute numbers are historical | user, PROMPT 21 |
| 29 | P-A13-1 rc2/rc3 worker nominal period | §4A.4, §316, §13-A (rc3 tuning) | rc2/rc3 worker nominal period 10 ms read as period_us = 10050; plan 4A.4 'per 10 ms' text clarified (a WORKLOAD-MODEL decision so the worker/lka_steer phase changes within a trial; busy_us and the rc3 criterion unchanged; evidence CONSISTENT-INFERRED) | user, PROMPT 22 |

## Open (not yet for the revision)

P-A7-4 measurement obligations; P-A8-6 (decided with the A12/A13 scenarios); P-A8-8 (reduced scope, A8f); P-A8-10 (P0 data, A14); P-A9-1 moved to row 27 (fallback F, A13); P-A11-1 moved to row 25 (ACCEPTED (b), PROMPT 20).
