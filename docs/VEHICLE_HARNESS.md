# Vehicle harness (A8): `lka_steer`, `actuator_gw`, `vehicle_plant`, `vmode`

Design record for plan §4A.1–§4A.3, §4A.6 (records), §5.2 and §13 step A (vehicle-mode source) as built in A8 (Prompt 10 rev 2 + Amendment 1). Platform facts cited here are in `docs/PLATFORM_FACTS.md` (rows "A8 …"); proposals are in `docs/PLAN_CHANGE_PROPOSALS.md` (P-A8-1 … P-A8-7). Every measured number below comes from a script output that is cited next to it. Evidence class: E-Q = measured in the QNX 8.0.5 guest, E-H = host computation.

Label for everything the plant produces: *illustrative consequence model; simplified kinematics; lane-assist contribution only; no driver model; not validated vehicle dynamics.*

## 1. Parameter inventory

### 1.1 Runtime parameters: one source each

The only source of every runtime value is `config/functions.json`. `scripts/lib/a8-params.py render` converts it to the key=value file that the processes read (`build/a8/a8.params`, which carries `config_sha256`). The processes have **no built-in defaults**: a missing, duplicate or unknown key is refused (`vehicle/common/bv_params.c`, `test_params`). The "origin" column says where the configured value comes from.

| key (rendered) | config path | value | origin |
|---|---|---|---|
| `period_us`, `deadline_us`, `warn_us` | `functions.lka_steer.period_ms/deadline_ms/warn_ms` | 10 / 5 / 3 ms | plan §4A.1 |
| (window, budget, class) | `functions.lka_steer.window_ms`, `.budget`, `.class` | 1000 ms; 0 misses, 0 warnings, 100 samples; safety-relevant | plan §4A.1 (carried for the supervisor; not used by A8 processes) |
| (`max_age_ms`, `unknown_reaction_ms`) | `functions.lka_steer.*` | 30 / 50 | plan §4A.8 table (LKA row); carried for the supervisor, not used in A8 |
| (`allowed_candidate_cpus`) | `functions.lka_steer.allowed_candidate_cpus` | [3] | plan §5.2 (comfort core) `[ASSUMPTION]` placeholder; not used in A8 |
| `work_us` | `lka_steer.work_us` | 1000 µs | gate `crit` load profile (~1 ms spin per 10 ms) `[ASSUMPTION]` |
| `start_lead_us` | `lka_steer.start_lead_ms` | 200 ms | `[ASSUMPTION]` (t0 = now + lead, rounded up to the period) |
| `max_plant_age_us` | `lka_steer.max_plant_age_ms` | 20 ms | plan §4A.3 |
| `k_y`, `k_psi` | `controller.*` | 0.1 rad/m, 0.8 rad/rad | plan §4A.3 `[ASSUMPTION]` (gains kept, §6) |
| `ring_capacity` | `actuator_gw.ring_capacity` | 16 | Amendment 1 A2 `[ASSUMPTION]` |
| `degrade_window/late`, `unavail_window/late`, `degraded_max_us`, `recover_window`, `unavail_recover_window`, `ramp_us` | `actuator_gw.*` | 10/3, 50/10, 300 ms, 50, 200, 200 ms | plan §4A.2 table `[ASSUMPTION]` |
| `wake_us` | `vehicle_plant.wake_ms` | 1 ms | `[ASSUMPTION]` (plan gives no wake rate; P-A8-3) |
| `substep_us`, `max_substeps` | `vehicle_plant.*` | 1 ms, 20 | plan §4A.3 |
| `v_mps`, `wheelbase_m`, `bend_start_m`, `bend_kappa`, `delta_max`, `departure_m` | `vehicle_plant.*` | 20 m/s, 2.7 m, 100 m, 1/250 m⁻¹ (0.004), 0.10 rad, 0.85 m | plan §4A.3 |
| `initial_mode` | `vehicle_plant.initial_mode` | DRIVE | `[ASSUMPTION]` |
| `lka_cpu/prio`, `gw_cpu/prio`, `plant_cpu/prio` | `placement.*` | 1/60, 2/64, 2/20 (all SCHED_FIFO) | plan §5.2, §10.1 |
| `timer_pulse_prio` | `placement.timer_pulse_priority` | 64 | `[ASSUMPTION]` (= gw priority) |
| `max_duration_s`, `attach_timeout_us`, `end_grace_us` | `run.*` | 60 s, 5 s, 2 s | `[ASSUMPTION]` |
| `lka_rec_cap`, `gw_rec_cap`, `plant_rec_cap` | derived by `a8-params.py` from `run.max_duration_s`, the periods and `run.record_margin` (1.2) | 7200, 7440, 80640 rows | derived (one place) |
| (CSV row upper bounds) | `run.*_csv_row_max_bytes` | 192, 256, 224 B | `[ASSUMPTION]`; used only by the capacity check; measured maxima over the baseline set 156, 207, 208 B (`results/logs/a8-csv-rowlen.txt`) |

The run arguments `--run-id` and `--duration-s` come from `scripts/run-harness.sh`. vmode's mode comes from its command line.

### 1.2 Structural compile-time constants (`vehicle/common/bv_limits.h`)

| constant | value | reason |
|---|---|---|
| `BV_MAGIC`, `BV_LAYOUT_VERSION`, `BV_INIT_READY` | "VH8A", 1, "READY" | identify the region and its layout, and mark completed initialisation; not tunable |
| `BV_RING_MAX` | 256 | the region has a fixed size; the configured capacity must be ≤ this |
| `BV_PEND` | 512 | the gw's per-cycle attachment table must exceed twice the ring bound, so that a backlog never aliases |
| `BV_HIST_MAX` | 256 | the longest verdict window the state machine can hold (the plan uses 200) |
| `BV_SEQ_RETRIES` | 1000 | bounds every seqlock read; when it is exhausted the section is UNAVAILABLE (never reused stale) |
| `BV_SEC_WORDS` | 16 | the payload size of a seqlock section (128 B) |
| `BV_SHM_NAME`, `BV_CSV_PREFIX` | `/ballast_a8_vehicle`, `/dev/shmem/ballast_run_` | fixed names; `/dev/shmem` has no directories (PLATFORM_FACTS A8 (g)) |
| pulse codes | CMD 1, TIMER 2 | protocol constants |

## 2. Processes and privilege

| process | CPU | policy / priority | identity | as run in A8 |
|---|---|---|---|---|
| `lka_steer` | 1 | FIFO 60 | plan: none needed; Prompt 10: non-root | **root (fallback)** |
| `actuator_gw` | 2 | FIFO 64 | root with default abilities; no `procmgr_ability()` call | root |
| `vehicle_plant` | 2 | FIFO 20 | plan: none; Prompt 10: non-root | **root (fallback)** |
| `vmode` | — | — | the plant's uid | **root (fallback)** |

Every process first sets its runmask **and** its inherit mask to `1 << cpu` and reads both back (`_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT`, zero masks = get only). It then sets SCHED_FIFO and the priority, and reads them back (`pthread_getschedparam`). On any mismatch it refuses to run (exit 3). The readback line is stored in each process's `.meta` file. All runs show `run=0x2/0x4 inherit=0x2/0x4 … -> OK` (`results/qnx/a8/summary.json`, `placement`).

**Deviation (root fallback).** Task 1 (b) measured that a **non-root sender cannot pulse a root-owned channel**: `MsgSendPulse` returns EPERM, both through `name_open` and through `ConnectAttach(pid, chid)`. The other directions work. The gw must be root (FIFO 64 needs `PROCMGR_AID_PRIORITY`), and lka must pulse it, so by the Prompt 10 decision rule all four harness processes run as root. The region is 0660, owned by root. vmode runs as root. Alternatives are in **P-A8-2**. Memory locking needs the same: `mlockall` from non-root is EPERM (A8 (h)); as root it succeeds in every run (`mlockall: EOK`).

**gw channel.** A received pulse sets the receiving thread's priority to the pulse's priority unless the channel is `_NTO_CHF_FIXED_PRIORITY` (A8 (c) prioflt: 64 → 10 on a default channel, stays 64 on a fixed one). `name_attach` cannot set that flag. The gw therefore creates its channel with `ChannelCreate(_NTO_CHF_FIXED_PRIORITY)` and publishes its pid and chid in its section; lka connects with `ConnectAttach`. This matters for every RT receiver in the plan (P-A8-4).

## 3. Shared region and startup barrier

There is one region, `/ballast_a8_vehicle` (`bv_region`, `vehicle/common/bv_shm.h`):

- **Header:** magic, layout version, size, ring capacity, creator uid, and `init_state`.
- **Five sections, one writer each:**
  1. lka status: t0, period, last cycle, heartbeat, `cmd_lost`, `final_cycle`, `done`;
  2. the command ring (§4);
  3. plant state: `plant_ts_us`, e_y, e_ψ, s, v, δ applied, `plant_lag`, `lag_us`, mode, `mode_seq`, ė_y;
  4. actuator state: applied δ, `fn_state`, last cycle, gw pid/chid, totals;
  5. mode request (vmode only).
- **Section mechanics:** sections 1, 3, 4 and 5 are seqlocks, with odd `seq` meaning a write in progress and a generation counter where 0 = INVALID (never written). Each has an alive flag. A read retries at most `BV_SEQ_RETRIES` times, then reports UNAVAILABLE; the caller flags the condition and never treats an old copy as current.

**Creation and attachment:**

- The plant creates the region with `shm_open(O_RDWR|O_CREAT|O_EXCL, 0660)`. On EEXIST it refuses to start, because a stale region is never reused. It then sizes and maps the region and memsets it, so every section is INVALID and the ring is empty. It writes the header and stores `init_state = READY` **last**, with a release store.
- gw, lka and vmode wait, bounded by `attach_timeout`, for the name and then for READY (acquire). They then check magic, version, size and ring capacity. Any mismatch is refused. Tests: `region_rejections` and `attach_wait_bounded`.
- Only the target run script removes the region: at the end of a run, or with `scripts/run-harness.sh --clean`.

**Startup order:** plant, then gw, then lka.

1. The gw publishes its pid/chid and alive=1, then waits (bounded) for lka's schedule.
2. lka waits (bounded) for the gw to be alive and for the plant's first state.
3. lka calibrates its work (§6), then publishes `t0 = now + lead`, rounded **up** to a multiple of the period (aligned releases, A8 (d)), together with `final_cycle`.
4. After t0 nobody waits on a peer. lka sleeps on its absolute schedule, the gw on its pulses, the plant on its own timer.

## 4. Command path, freshness and the state machine (Amendment 1 A2–A4)

**Ring (section 2).** The ring is bounded SPSC, with capacity 16 from config, preallocated in the region. lka owns `head` and the gw owns `tail`, both 64-bit. An entry holds `cmd_seq`, `cycle`, `release_us`, `visible_us`, `post_publish_us`, `delta_lka`, `plant_age_seen`, `flags` and a pad, 64 B in total. `cmd_seq` is 32-bit and compared with serial-number arithmetic: the int32 difference handles the wrap at 2^32 (`sequence_wraps_at_2_pow_32`).

**Publication (lka), in this order:**

1. Fill every field of the free slot.
2. Take `visible_us` as the **last** step.
3. Publish with **one** release store of `head`. This store is the visibility event.
4. Take `post_publish_us` and store it into the slot (a relaxed atomic; the gw may read 0).
5. Send the pulse.

If the ring is full, the command is not written and nothing is overwritten. `cmd_lost` is incremented, the row is flagged, and lka never waits. Tests: `ring_visible_is_last_step_before_head_store`, `ring_backlog_and_overflow_never_overwrites`, `ring_spsc_concurrent_in_order_intact`.

**Boundary resolution (A3).** `visible_us` is an observation taken just before the visibility event, so a boundary decision (`visible_us ≤ D_c`) is resolved no better than the gap between `visible_us` and `post_publish_us`:

- Task 1 (i), 3 × 100000 publications: p50 24–25 ns, p99 26–32 ns, max 8.1 µs / 91.2 µs / 13.9 µs (`results/logs/a8-task1-i-gap.txt`).
- In the R-A runs, at µs resolution: p50 0, p99 1, max 5 µs (`results/qnx/a8/summary.md`).

The boundary tests in `tests/vehicle/test_gw.c` say so in their header comment.

**gw decision rule.** At every handling, whether woken by the CMD pulse from lka or by its own TIMER pulse:

1. Stamp `handled_us`.
2. Drain the ring and attach each entry to its cycle. Each entry is classified in this order:
   - a decreasing `cmd_seq` is rejected (`dec_rejected`);
   - an equal `cmd_seq` is a duplicate (`dup_ignored`);
   - an entry for an already decided cycle is DISCARDED (`discarded`). If that cycle was judged LATE although the entry's `visible_us ≤ D_c`, it also counts as `race_discarded`;
   - a second entry for an attached cycle is `dup_ignored` (the first wins);
   - an entry too far ahead is `malformed`.
3. Decide undecided cycles **strictly in cycle order**. Cycle c, with `D_c = release_c + 5 ms`, is:
   - **FRESH** if an attached entry has `visible_us ≤ D_c` (inclusive). This is decided immediately, even before `D_c` (the event path).
   - **LATE** if `handled_us ≥ D_c` and no such entry exists.
   - Otherwise the gw stops deciding until the next wake.
4. Several cycles decided in one handling are applied in order (`timer_handling_with_multiple_queued_commands`).

**Apply rule (A4):**

- A cycle's command is applied **if and only if** the cycle is judged FRESH, even when the gw handles it after `D_c`. In that case `gw_late_handling` = 1 (`a4_fresh_applied_even_when_handled_after_deadline`).
- A LATE cycle holds the last applied value, and a command for it that arrives later is DISCARDED, never applied (`a4_late_holds_and_late_command_discarded`).
- An empty ring at `D_c` gives LATE (`empty_ring_gives_late_at_deadline_only`).

**Timing values recorded:**

- `e2e_us = visible_us − release_us` `[ASSUMPTION]`. The plan says "received by actuator_gw − release", so this differs; see P-A8-1.
- `rx_delay_us = handled_us − visible_us`.
- `compute_us = finished − release` (diagnostic).
- warn = FRESH and `e2e_us > warn_us` (3000 µs exactly is not a warning: `warning_boundary`).

**Timer: one-shot, absolute, re-armed after every handling at `D` of the first undecided cycle.** I chose this over a periodic timer for three reasons:

1. The deadline comes from the schedule lka published, so it can never drift from it.
2. After the gw itself runs late, there is no queue of missed expiries to drain: one handling decides every cycle whose deadline has passed.
3. When a cycle is decided early by the event path, the next expiry moves to the next cycle's deadline, so no useless timer wake happens.

Measured: in R-A every cycle was decided by the event path (`wake_timer` 0 of 6000 per run). In R-B the timer decided all 2053 LATE cycles after the kill.

**State machine (plan §4A.2, exactly).** One evaluation per cycle, after the verdict. "Last N cycles" includes the current cycle.

- ACTIVE → DEGRADED: ≥ 3 late in the last 10.
- DEGRADED → UNAVAILABLE: ≥ 10 late in the last 50, **or** time in DEGRADED > 300 ms, measured as (cycle − entry cycle) × period.
- DEGRADED → ACTIVE: 0 late in the last 50.
- UNAVAILABLE → ACTIVE: 0 late in the last 200.

Output in UNAVAILABLE ramps linearly to 0 over `ramp_us/period` = 20 cycles, starting from the value held at entry; step 1 is the entry cycle. Fresh commands are not applied while UNAVAILABLE. After UNAVAILABLE → ACTIVE, the output ramps in over 20 cycles as `cmd × k/20` on FRESH cycles and holds on LATE cycles.

Boundary tests:

- 2/10 stays ACTIVE and 3/10 degrades;
- the 10th late of 50 lands at cycle 9 = 90 ms;
- 300 ms in DEGRADED stays, 310 ms goes UNAVAILABLE;
- 199 clean cycles are not enough and 200 are;
- the ramps hold to 1e-15.

**Finding:** with these thresholds, DEGRADED → ACTIVE can never happen in a real sequence. The late cycles that caused DEGRADED stay in the 50-cycle window longer than the 300 ms limit, so the run always reaches UNAVAILABLE first (`sm_characterisation_degraded_to_active_unreachable_with_plan_thresholds`). The row is implemented and tested directly through the transition table (`sm_transition_table_rows`). See **P-A8-6**.

## 5. Plant (`vehicle_plant`)

**Wake and integration.** The plant wakes every 1 ms on an absolute `clock_nanosleep` `[ASSUMPTION; P-A8-3]`, then:

- integrates the elapsed monotonic time in 1 ms explicit-Euler sub-steps, at most 20 per wake;
- carries a remainder shorter than one sub-step to the next wake;
- if time is still left after 20 sub-steps, advances over the whole remainder in **one explicit-Euler step**, sets `plant_lag = 1` and records `lag_us` `[ASSUMPTION]`. The plan says "single analytic step"; see P-A8-3.

When a wake comes so late that the next 1 ms point has already passed, the plant skips to the next future point instead of bursting; the integrator covers the gap. These skips are counted as `skipped_wakes`.

**Model.** Inputs are δ = the gw's applied value, clamped to ±0.10 rad, and v = 20 m/s (0 in PARKED). κ(s) is 0 below 100 m and 1/250 m⁻¹ from 100 m on (one shared function, `bv_kappa`, used by the controller too). Departure is |e_y| > 0.85 m (strict). TLC = (0.85 − |e_y|)/|ė_y| when moving outward; it is 0 when departed and −1 when not approaching a line. The actuator section is read each wake: INVALID (gw not started) or UNAVAILABLE gives δ = 0 for that wake, counted in the `.meta` file `[ASSUMPTION]`.

**Remainder-step error (E-H, `results/host/a8/plant_error_table.csv`, from `make host-artifacts`).** The table compares the remainder step against 1 ms sub-steps over the same gap; |Δe_ψ| ≤ 1.8e-15 rad and |Δs| ≤ 4.8e-13 m in every case.

| state | gap 21 ms | 35 ms | 100 ms | 500 ms |
|---|---|---|---|---|
| bend, δ = 0, e_y 0.2 m, e_ψ 0.01 rad: \|Δe_y\| m | 0 | 1.680e-04 | 5.056e-03 | 1.839e-01 |
| bend, δ = Lκ (feed-forward), centred: \|Δe_y\| m | 0 | 6.532e-09 | 1.966e-07 | 7.152e-06 |
| bend, δ = +0.10 (clamp), e_y 0.5 m, e_ψ −0.02 rad: \|Δe_y\| m | 0 | 1.393e-03 | 4.191e-02 | 1.513e+00 |

The error is first order in the remainder and is flagged whenever it occurs. **In every A8 QNX run `lag_events` = 0**, so no remainder step was ever taken (`summary.md`).

**PARKED** `[ASSUMPTION; P-A8-5]`:

- The plant applies v = 0, so the state freezes.
- lka keeps cycling and commands δ = 0 with the "inactive" flag.
- The gw keeps judging freshness, because the commands still come.

R-C: 7003 plant rows in PARKED, all with v = 0.000 and e_y fixed at 0.0, with s held at 100.02 m; lka inactive for 700 cycles; 0 LATE (`summary.md`). From vmode's request to the plant publishing the new mode took +991 µs (PARKED) and +1830 µs (DRIVE), as printed by vmode in `results/logs/a8-run-a8-RC-20261203T024623.txt`. These are single samples.

## 6. Controller (`lka_steer`)

**Cycle structure.** Each cycle releases on the absolute schedule `t0 + c·period` and then:

1. reads the plant section (seqlock);
2. `bv_lka_decide` produces the command:
   - plant state unreadable, or older than 20 ms → **hold** the last command, flag `stale_plant` (20 ms exactly is still fresh);
   - mode PARKED → δ = 0, flag `inactive`;
   - otherwise δ = L·κ(s) − k_y·e_y − k_ψ·e_ψ;
3. runs the synthetic work;
4. publishes (§4).

**Gains.** The gains are kept: they are well damped. Host sanity, labelled *not a claim* (`results/host/a8/test_model_output.txt`):

- linearised damping ratio 0.770, natural frequency 3.849 rad/s;
- closed loop over 30 s (straight, then the bend): max |e_y| 0.00165 m, 1 zero crossing;
- with no assist from the bend entry, the car leaves the lane after 1.032 s.

On QNX, max |e_y| in R-A is 0.000898–0.001265 m (`summary.md`). No P-A8 gain proposal.

**Synthetic work** (`work_us` 1000, the gate crit's load profile):

- The work is a spin loop with a compiler barrier. Smoke run `a8-RA-20261203T023215`: GCC −O2 had folded crit's loop, the calibration read 0 µs and no work was done. Fixed: lka now refuses an invalid calibration.
- The iteration count is calibrated **under the run's own periodic pattern**: 3 rounds × 10 absolute-timed periods, using the median of each round.
- The first R-A…R-D set used a back-to-back calibration and gave a work part of 0.96–1.41 ms (p50) instead of 1.0 ms. It is **superseded** (listed in `summary.md`), and the whole set was rerun.
- Even with the periodic calibration, the in-run work part is steady within a run but differs between runs: p50 995, 1009, 1199 µs (R-A), 1130 (R-C), 630 (R-D). In R-D it changed between calibration and the run. The cause is `[UNVERIFIED]`. A candidate is the guest vCPU thread landing on a different host CPU per run, because the QEMU pin is a process-wide mask over 0,2,4,6, not per-vCPU pinning (PLATFORM_FACTS A8 run row). Every e2e figure must be read together with that run's work part, which `summary.md` reports per run.

## 7. Records

**In-run storage.** Each process records into a preallocated array: capacity comes from the rendered config, the array is allocated before the run, pre-touched, and locked with `mlockall(MCL_CURRENT|MCL_FUTURE)`. There is no allocation, I/O or printing in the loop. Capacity is checked before start: a requested duration that needs more rows than the capacity is refused (`records_overflow_and_capacity`). On overflow, recording stops, `drops` counts the lost rows, and the run is marked INCOMPLETE (`complete=0` in the `.meta` file).

**Output files.** After the run each process writes `/dev/shmem/ballast_run_<run_id>_<process>.csv` and a `.meta` file (key=value: placement readback, mlock result, config sha256, counters, completeness), both with `O_CREAT|O_EXCL`. `boot_id` comes from `/dev/shmem/ballast_boot_id`, or the literal `NONE`.

**Columns.** In each file, the prompt's columns come first and the extras follow:

- **lka:** run_id, boot_id, ts_us, cycle, release_us, compute_us, cmd_seq, visible_us, inactive, stale_plant, post_publish_us, cmd_lost; extras: delta_lka, plant_age_us, ring_full, injected.
- **gw:** run_id, boot_id, ts_us, cycle, cmd_seq, visible_us, e2e_us, rx_delay_us, fresh, late, warn, discarded, dup_ignored, gw_late_handling, fn_state, applied_delta, handler_cycles, ring_depth, race_discarded; extras: dec_rejected, malformed. The counters are cumulative; handler_cycles is the ClockCycles count of the handling that decided the row.
- **plant:** run_id, boot_id, ts_us, plant_age_ms, plant_lag, lag_ms, e_y, e_psi, s, delta_applied, tlc_ms, mode; extras: plant_ts_us, substeps, e_y_dot, v, act_read, mode_read.

**Host side.** `scripts/run-harness.sh` copies the files to `results/raw/a8/<run_id>/` (ignored by git), checks each against the target's sha256, and only then removes the target copy.

**Capacity check (A5 iii, `results/logs/a8-task1-g-capacity.txt`).**

- Upper bound per run: 21350400 B (20.36 MiB), against FreeMem 3871 MiB.
- Rule: at most 10% of free RAM `[ASSUMPTION]`, i.e. 405903769 B.
- Decision: durations and capacities are kept as configured.
- The configured row upper bounds hold: the longest rows over the six baseline runs are 156 (lka), 207 (gw) and 208 (plant) B, including the newline (`results/logs/a8-csv-rowlen.txt`). The plant's margin is only 16 B.

## 8. Fault injection (test build only)

`lka_steer_test` is built with `-DBV_TEST_BUILD`. The production `lka_steer` rejects these flags as unknown arguments.

| flag | what lka does | expected gw outcome | R-D result (`summary.md`) |
|---|---|---|---|
| `--inject-dup-at 300` | after the normal publication, pushes the same entry again | `dup_ignored` +1, cycle 300 FRESH | `dup_ignored` 1 at cycle 300, FRESH |
| `--inject-dec-at 600` | adds an entry with cycle 599 and `cmd_seq` 600, lower than 601 | `dec_rejected` +1 | `dec_rejected` 1 at cycle 600 |
| `--inject-late-at 900` | busy-waits to `D + 1 ms` before publishing | cycle 900 LATE, the late entry DISCARDED | cycle 900 LATE, `discarded` 1 at cycle 901; state stays ACTIVE (1 late in 10) |

## 9. Runs and tooling

| step | command | what it does |
|---|---|---|
| build | `scripts/build-qnx.sh` | builds `build/a8/` with `qcc -V gcc_ntox86_64`, `-Werror`; writes SHA256SUMS and BUILDINFO |
| run | `scripts/run-harness.sh <RA\|RB\|RC\|RD> <s>` | checks `pin-qemu.sh --verify` and refuses unless TIMING-READY; installs and verifies the binaries on the target by sha256; runs `scripts/target/a8-run.sh`, which starts the processes, applies the scenario actions on the guest (RB `kill -9` lka at about 10 s, RC `vmode` at about 5 s and 12 s) and removes the region; fetches and verifies the outputs; checks for leftovers |
| analyse | `scripts/analyze-harness.py` | writes `results/qnx/a8/summary.{md,json}` |

## 10. First QNX baseline (E-Q; `results/qnx/a8/summary.md`)

All figures are from the rerun set. The superseded set and the three smoke runs are listed as excluded in `summary.md`.

**R-A, 3 × 60 s, pooled:**

- 18000 cycles: 0 LATE, 5 warnings (e2e > 3 ms); per run 2, 1, 2.
- e2e (FRESH): p50 1302, p99 1615, max 3997 µs.
- lka wake lateness: p50 272, p99 409, max 2912 µs.
- gw rx_delay: p50 22, max 2794 µs.
- gw handler time per handling: max 122.5 µs, an observed maximum, not a WCET bound; p99 per run 9.4–25.0 µs.
- 0 stale cycles, 0 lost commands, ring depth max 1, 0 lag events.
- Every warning cycle had a late lka wake of 1756–2912 µs, with a work part of 1031–1499 µs (`results/logs/a8-warn-cycles.txt`). They breach the plan's LKA budget of 0 warnings per 1 s window in 5 of 180 windows; see **P-A8-7**.

**R-B, 30 s, lka killed with `kill -9` at about 10 s.** Times below are from the deadline of the first missing command.

| event | time | cycle |
|---|---|---|
| first missing command's deadline | 9.475 s after t0 | 947 |
| DEGRADED | +20 ms | 949 |
| UNAVAILABLE | +90 ms | 956 |
| applied δ reaches 0 | +280 ms | 975 |
| lane departure | +1214 ms | — |

At UNAVAILABLE the car was still centred (e_y 4.2e-06 m, s 201.96 m, in the bend). The plant keeps running after the departure, which is why max |e_y| is meaningless in R-B.

**R-C, 20 s:** PARKED at about 5 s, DRIVE at about 12 s. 0 LATE; 700 inactive cycles; the state is frozen while PARKED.

**R-D, 20 s:** the injections behave as in §8; otherwise 1999 FRESH; final state ACTIVE.

## 11. Deviations and open items

- **Root fallback for all harness processes:** §2, P-A8-2.
- **e2e definition:** P-A8-1.
- **Remainder step and plant wake:** P-A8-3.
- **Fixed-priority channel requirement:** P-A8-4.
- **PARKED semantics:** P-A8-5.
- **Unreachable DEGRADED → ACTIVE:** P-A8-6.
- **Baseline warnings vs the 0-warning budget:** P-A8-7.
- **Variable synthetic-work cost across runs:** §6. Cause `[UNVERIFIED]`.
- **Forward-action thread priority:** plan §5.2 says the supervisor forward-action thread's priority "value fixed in A8". Prompt 10 did not ask for it and lists the supervisor as out of scope, so it is **not decided here** and stays open.
- **gw WCET:** the handler time above is an observation from 3 runs, not a bound. The plan's "WCET measured in step A" remains open.
- **Timer pulse granularity:** pulses and absolute sleeps expire on the 1 ms tick (A8 (c), (d)), so a gw timer verdict lands up to about 1 ms after D_c. In R-B, the DEGRADED and UNAVAILABLE times above are D-based (cycle) times. The gw's handling times are in the gw CSV (`ts_us`).
