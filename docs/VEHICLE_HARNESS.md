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
| `region_attach_timeout_us` (A8c) | `run.region_attach_timeout_ms` | 2 s | `[ASSUMPTION]` (Prompt 12 Task 3) |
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

**A8c attach fix (design, written before the implementation; Prompt 12 Task 3 + Amendment 1 item 3).** Inspection of the A8 protocol:
- (a) A READY flag exists: `init_state` (`vehicle/common/bv_shm.h:98`), value `BV_INIT_READY` (`vehicle/common/bv_limits.h:8`).
- (b) It is published with a release store after the memset and the header (`vehicle/common/bv_shm.c:119`) and checked with an acquire load (`vehicle/common/bv_shm.c:126`).
- (c) The attacher validates magic, layout version, size and ring capacity (`bv_shm.c:127-130`). `creator_uid` is stored (`bv_shm.c:117`) but not checked. The header has no generation, creator pid or run identity.
- (d) A stale region left by an earlier run in the same boot has READY set and a valid header, so A8's attach **accepts it**. The new plant then refuses to start (next point), but gw, lka and vmode would run on the stale state.
- (e) The creator uses `O_CREAT|O_EXCL` (`vehicle/common/bv_qnx.c:80`); on EEXIST it refuses and exits 4. Only the run script removes the region.
- The A8b race: `bvq_region_attach` (`bv_qnx.c:100-112`) checks `st_size` once. An attach between the plant's `shm_open` and its `ftruncate` (`bv_qnx.c:80-87`) therefore fails with size 0 instead of waiting.

Smallest compatible change: no layout change, no ABI change, no change to the creator.
1. The attacher waits in one bounded loop, polling with a 1 ms sleep, until it can accept the region. Each blocking state is retried until the timeout:
   - no name (ENOENT);
   - a size other than `sizeof(bv_region)`, which includes 0 before `ftruncate`;
   - READY not set (acquire load).
2. Identity mismatches fail at once with their own code, as in A8: wrong magic, version, size or ring capacity after READY.
3. **Stale-state rejection (a stricter attach check):** the region is accepted only when the plant section is alive and its generation **advances** during the wait. The plant writes that section on every 1 ms wake (`vehicle/vehicle_plant/vehicle_plant.c`). A region left by a crashed plant has a frozen generation, and one left by an orderly exit has alive 0. Neither is ever accepted.
4. The wait is bounded by a new parameter, `region_attach_timeout_us`, from `run.region_attach_timeout_ms` = 2000 `[ASSUMPTION]`. `attach_timeout_us` keeps its A8 role for the startup barriers.
5. A timeout returns a distinct code per blocking state:
   - no name;
   - size;
   - not READY;
   - not live / stale.
   An open error other than ENOENT and a map error are also distinct. The process logs the code, the last size and errno, then exits 4 as before.
6. The loop is pure logic with injected effects (`bv_region_attach_wait` in `vehicle/common/bv_shm.c`). It has host tests for:
   - attach before create, after create before `ftruncate`, after `ftruncate` before READY, then READY and live;
   - a timeout when never ready;
   - a stale region, frozen or with alive 0;
   - identity mismatches;
   - open and map errors.

**A8c attach fix, implemented:**
- Code: `bv_region_attach_wait` in `vehicle/common/bv_shm.c`; the shm effects in `bvq_region_attach` (`vehicle/common/bv_qnx.c`); `region_attach_timeout_us` passed by `lka_steer`, `actuator_gw` and `vmode`.
- Host tests: `tests/vehicle/test_shm.c` (`attach_*`) and `tests/vehicle/test_params.c`.
- QNX: 8 consecutive R-A starts of 15 s each, plus one negative check (gw started with no plant: code 10 after 2 s, exit 4, nothing left behind). Results in `results/logs/a8c-task3-starts.txt`.
- **Evidence scope:** the A8 and A8b R-A results come from the **pre-fix** binaries. The change touches startup only: the region attach and its timeout. The cycle logic, the timing path, the records and every other parameter are unchanged.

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
- **Harness startup race (A8b, observed once in 7 starts, not fixed):** `bvq_region_attach` (`vehicle/common/bv_qnx.c:100-112`) checks the region size once; the plant creates the object (`O_CREAT|O_EXCL`, line 80) before `ftruncate` (line 87), so an attach in between fails with exit 4 instead of waiting (`results/logs/a8-run-a8-RA-20261203T135933.txt`). Needs a fix (retry the size check until `attach_timeout`) in a later step; see §12. **Fixed in A8c** (§3, "A8c attach fix"); the A8 and A8b evidence comes from the pre-fix binaries.
- **Timer pulse granularity:** pulses and absolute sleeps expire on the 1 ms tick (A8 (c), (d)), so a gw timer verdict lands up to about 1 ms after D_c. In R-B, the DEGRADED and UNAVAILABLE times above are D-based (cycle) times. The gw's handling times are in the gw CSV (`ts_us`).

## 12. Known baseline noise (A8b)

Measurement only (Prompt 11 rev 2 + Amendment 1, 3 Dec 2026). The harness binaries, sources, parameters and thresholds are unchanged; no mitigation was applied and no variant was run. Every number below comes from `results/qnx/a8b/summary.json` (generated by `scripts/analyze-noise.py`; the cited ranges by `scripts/lib/a8b-facts.py` into `results/logs/a8b-facts-ranges.txt`). Raw data: `results/raw/a8b/<RUN>/` (ignored; sha256 list `results/qnx/a8b/raw-manifest.sha256`). Evidence: guest E-Q, host E-H. Configuration: `config/diag.json`.

### 12.1 Instruments

- **Hiccup detector** (`vehicle/diag/hiccup.c`, pure logic `vehicle/diag/hc_logic.c`, tests `tests/vehicle/test_hiccup.c`): pinned (runmask read back), FIFO 60 (read back), `mlockall`, spins on `ClockCycles()` and records every gap above 50 µs as an interval on the common `CLOCK_MONOTONIC` axis, using its own start and end anchors (`QTIME_FLAG_GLOBAL_CLOCKCYCLES` is not set on this guest, so counters are not assumed synchronized across CPUs). The run is invalid when the measured cycle rate differs from the syspage `cycles_per_sec` by more than 1e-4 relative. A gap is an upper bound of the stall by one loop iteration (min 9–10 ns, median 11–12 ns).
- **Host sampler** (`scripts/host-sampler.py`, tests `tests/scripts/test_host_sampler.py`): pins itself to host CPUs 8–11 (E-cores, no SMT sibling of 0, 2, 4, 6) and reads every QEMU thread's schedstat, last CPU and context switches, `/proc/stat` of CPUs 0–7 and the frequency of 0, 2, 4, 6 every 100 ms. Threads are keyed by (tid, start time). It changes no host setting.
- **Calibration probe** (`vehicle/diag/calprobe.c`): `lka_steer`'s `spin()` and calibration block copied byte for byte (`tests/scripts/test-calprobe-verbatim.sh`).
- **Runs** (`scripts/run-diag.sh`): TIMING-READY before and after each run, target checked clean before and after, outputs fetched and checked by sha256. H-0 guest idle with the sampler (×1); H-1 one spinner on guest CPU 1 (×3); H-2 spinners on guest CPUs 1, 2, 3 at once (×3); H-3s / H-3n the A8 harness R-A 60 s with / without the sampler (×3 each, order n, s, n, s, n, s); CAL the calibration probe. 15 runs, 14 valid; the invalid one (H-3n 135932, the startup race of §11) was rerun once (H-3n 140815), and both are reported.

### 12.2 Results

**Tick and timebase (5.6):** `ClockPeriod` 1000000 ns, `clock_getres(CLOCK_MONOTONIC)` 1000000 ns, `qtime->nsec_inc` 1000000 ns, `qtime->flags` 0x2 (not tickless), `cycles_per_sec` 2494181693 on this boot; measured rate within 5.516e-09 relative. `lka_steer` wakes with `bvq_sleep_until_us` (`vehicle/common/bv_qnx.c:27-36`, `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)`), called at `vehicle/lka_steer/lka_steer.c:121`. SUPPORTED INFERENCE: on a 1 ms tick without tickless mode, an absolute expiry is serviced at the next tick, so the tick alone contributes a lateness in [0, 1 ms) that is fixed for a given phase between the 10 ms release grid and the tick. The observed minimum lateness of 98–221 µs per run and p50 of 207–284 µs fit such a fixed phase plus wake-up cost. Lateness above 1 ms cannot come from the tick alone.

**Busy vCPUs (H-1, H-2, CAL load; 14 detector files):** no gap above 1 ms anywhere; largest 816.939 µs. H-1: 51–113 gaps per 60 s, max 172.779–655.262 µs. H-2: 2–211 gaps per CPU, max 289.326–816.939 µs.

**Cross-CPU overlap (H-2, Amendment 1):** strict overlap on the common window; null model = shift all gaps of one CPU by a uniform offset modulo the window, splitting at the boundary, 1000 trials, seed 20261203, both CPUs shifted in turn; everything computed unexpanded and expanded by e_pair = max anchor error (185–391 ns).
- 135342: each pair shares 1 gap (fractions 0.0088–0.0133); null p95 equals that one-hit fraction, so the pair overlap is not distinguishable from chance at p95. One 3-CPU episode of 259.117 µs.
- 135446: 0 shared gaps, 0 episodes.
- 135550: each pair shares 1 gap out of only 2, 13 and 36 gaps; null mean ≈ 0, null p95 0. One 3-CPU episode of 289.211 µs.
- Expansion changes no count. Simultaneous gaps on all three CPUs in two of three runs (one event each) suggest an occasional whole-VM pause, but they do not prove host preemption. The remaining gaps are not shared, which does not by itself prove per-vCPU host preemption either.

**Host (H-0 … CAL):**
- Sampler cost 11.551–12.79 ms CPU per s; longest interval 102.526457 ms; coverage 1.0; 0 missed; 0 read errors.
- Frequency of host CPUs 0, 2, 4, 6: 389563–4415331 kHz.
- irq 0 and steal 0 ticks/s; softirq ≤ 0.21 ticks/s.
- Non-QEMU busy per watched core: 0.105–0.137 s/s with an idle guest (H-0), at most 0.167 s/s in later runs.
- vCPU threads migrate among 0, 2, 4, 6 in every run: H-2 4–42, H-3s 87–197 migrations per thread per run.
- In H-3s, tid 6140 (guest CPU 2 by inference) had run_delay 0.791, 3.611 and 4.141 ms/s (max per 100 ms: 0.71, 3.677, 3.983 ms); the other vCPU threads had 0.025–0.138 ms/s.
- Thread events: 18 `exited`, no TID reuse.

**Harness (H-3) against A8 R-A:**

| set | run | wake lateness min / p50 / p99 / p99.9 / max (µs) | e2e p50 / p99 / p99.9 / max (µs) | warnings | LATE | work part p50 (µs) |
|---|---|---|---|---|---|---|
| H3n | `a8b-H3n-20261203T135702` | 98 / 207 / 307 / 384 / 1977 | 1338 / 1477 / 1751 / 3185 | 1 | 0 | 1135 |
| H3n | `a8b-H3n-20261203T140200` | 137 / 244 / 369 / 422 / 505 | 1237 / 1372 / 1454 / 2044 | 0 | 0 | 999 |
| H3n | `a8b-H3n-20261203T140815` | 184 / 255 / 374 / 456 / 2207 | 1229 / 1396 / 1641 / 3257 | 1 | 0 | 971 |
| H3s | `a8b-H3s-20261203T135817` | 106 / 269 / 344 / 391 / 1295 | 1224 / 1342 / 1371 / 2118 | 0 | 0 | 1000 |
| H3s | `a8b-H3s-20261203T140044` | 128 / 234 / 345 / 435 / 1294 | 1371 / 1519 / 1721 / 2531 | 0 | 0 | 1167 |
| H3s | `a8b-H3s-20261203T140314` | 146 / 254 / 367 / 431 / 1347 | 1252 / 1365 / 1467 / 2853 | 0 | 0 | 1001 |
| A8 R-A | `a8-RA-20261203T024202` | 221 / 284 / 424 / 517 / 2912 | 1298 / 1465 / 1784 / 3943 | 2 | 0 | 1009 |
| A8 R-A | `a8-RA-20261203T024315` | 208 / 271 / 409 / 513 / 1756 | 1475 / 1641 / 1886 / 3256 | 1 | 0 | 1199 |
| A8 R-A | `a8-RA-20261203T024428` | 192 / 258 / 391 / 476 / 2733 | 1258 / 1418 / 1636 / 3997 | 2 | 0 | 995 |

The [GATE] reference is a C0 pinned maximum of about 1.45–2.0 ms; every e2e maximum above is higher. The sampler's presence shows no worsening (H-3s warnings 0, 0, 0; H-3n 1, 0, 1). That is 3 runs against 3 under the same host state, so no significance is claimed.

**Calibration (5.5):**
- `lka_steer.c:68-89`: 3 rounds × 10 periods; each period has an absolute wake, then `spin(work_iters)` timed with `bvq_now_us()` (`CLOCK_MONOTONIC`). The count is rescaled by `work_us` / median after each round.
- C-idle: count 2731857–3797108 (spread / median 0.389); execution p50 per repetition 698–1433 µs (median 978).
- C-load: count 2548471–3800425 (spread / median 0.479); execution p50 954–1715 µs (median 1118).
- All 60 repetitions are listed in `results/qnx/a8b/summary.md`.
- Both the count and the cost of a fixed count vary, so the work part of a run is not a stable 1000 µs (in-run p50: A8 995–1199 µs; A8b 971–1167 µs). See P-A8-8.

### 12.3 Interpretation (5.7)

| hypothesis | OBSERVED | SUPPORTED INFERENCE | UNVERIFIED CAUSE | what would settle it |
|---|---|---|---|---|
| H-a host vCPU thread preemption or migration | vCPU threads migrate among 0, 2, 4, 6 in every run (H-3s 87–197 per thread). During the harness, tid 6140 had run_delay up to 4.141 ms/s, with a max of 3.983 ms in one 100 ms sample; the others had 0.025–0.138 ms/s. | Host run_delay of the vCPU that hosts gw and plant is the largest host-side delay seen and is of the order of the > 1 ms late wakes. The 100 ms resolution cannot align it to individual late cycles. | `[UNVERIFIED]` | host scheduler trace (`perf sched` / `trace-cmd`, sudo) aligned to guest timestamps; one-to-one vCPU pinning variant |
| H-b other host load on the cores | non-QEMU busy 0.105–0.137 s/s per watched core with an idle guest; ≈ 0 (at most 0.167) in later runs; irq 0, steal 0, softirq ≤ 0.21 ticks/s | Other host load exists but is small; irq and steal are not involved on 0, 2, 4, 6 | `[UNVERIFIED]` | host trace of what runs on 0, 2, 4, 6 at the late wakes; host irq affinity variant |
| H-c frequency or SMT effects | frequency 389563–4415331 kHz on 0, 2, 4, 6. Calibration cost per iteration 0.255–0.407 ns (C-idle). SMT siblings 1, 3, 5, 7 busy 0.0008–0.0038 s/s in H-3s and at most 0.1281 s/s in H-0 (idle guest). | Frequency changes are large enough to explain the variation in work cost (P-A8-8) and may add a ramp on wake. SMT contention is unlikely at that sibling load. | `[UNVERIFIED]` | fixed-frequency variant (cpupower / min_freq, sudo) and re-measure |
| H-d guest timer or interrupt delay | 1 ms tick, not tickless; minimum wake lateness 98–221 µs per run, p50 207–284 µs | Tick phase explains a fixed part below 1 ms, not the > 1 ms tail | `[UNVERIFIED]` | guest-side trace (tracelogger) of the timer interrupt and the wake, in a later step |
| H-e caused by the harness itself | the gw/plant vCPU carries the largest run_delay in H-3s; work part p50 971–1199 µs per run; one startup race | Part of the e2e spread is the harness's own variable work size (P-A8-8); a fixed or time-based work size is needed before load comparisons | `[UNVERIFIED]` | rerun after the P-A8-8 fix |
| H-f not determined | busy vCPUs never stall > 1 ms (max 816.939 µs), yet the sleeping harness sees wake lateness up to 2207 µs | The idle-to-wake path (host wake-up placement, frequency ramp, idle-state exit, guest timer delivery) is the most likely area | `[UNVERIFIED]` | the traces and variants above |

**Confounders:** (1) the host sampler shares package power, thermal and frequency limits with CPUs 0, 2, 4, 6 even on separate cores; quantified only as H-3s vs H-3n. (2) Spinner load keeps a vCPU 100 % busy with no idle exit, while the harness sleeps most of each period. H-3 is therefore the reference for the baseline, and H-1/H-2 only show the platform under sustained load.

**Candidate mitigations (none applied; the user decides):**

| mitigation | needs | risk |
|---|---|---|
| one-to-one vCPU-to-host-core pinning (per vCPU tid) | per-thread `taskset` on the user's own QEMU process (no sudo); a reliable vCPU-tid mapping (QMP `query-cpus-fast`) | low; changes the A3 pinning procedure (plan contract), so needs a proposal |
| moving other QEMU threads (main loop, I/O) off the vCPU cores | as above | low |
| host irq affinity away from 0, 2, 4, 6 | sudo | medium (system-wide) |
| `isolcpus` / `nohz_full` for 0, 2, 4, 6 | sudo, kernel command line, reboot | medium; affects the whole host |
| fixed frequency / limited C-states (cpupower, `min_freq`, `intel_idle.max_cstate`) | sudo; the last needs a reboot | medium; thermal and power |

## 13. Idle-wake attribution (A8c)

### 13.1 Pre-registered grouping and decision boundaries (copied verbatim from Prompt 12 Amendment 1 items 4 and 5; written before any A8c wake run; not to be changed afterwards)

EXPERIMENT GROUPING (Task 5) - fixed here, copy verbatim into docs/VEHICLE_HARNESS.md BEFORE any run
 Datasets (each run is 120 s, 12000 wakes):
 - W-A1s (PRIMARY): wakeprobe on guest CPU 1, standard pinning, host sampler ON: 3 runs.
 - W-A1n: wakeprobe on guest CPU 1, standard pinning, host sampler OFF: 3 runs (alternate n,s,n,s,n,s as in Task 5.2).
 - W-A2 and W-A3 (EXPLORATORY): guest CPU 2 and CPU 3, sampler ON, 1 run each. Never pooled with anything.
 - W-B (keep-hot, sampler ON): 3 runs. W-C (variant V-A, sampler ON): 3 runs.
 Comparisons (the only ones allowed):
 - W-B vs W-A1s; W-C vs W-A1s; W-A1s vs W-A1n (the sampler effect). Nothing else is pooled or compared; CPU 2 and CPU 3 are reported alone.
 - Report every individual run and the pooled result only within its own dataset.
 Metrics: PRIMARY threshold = wake lateness > 1000 us; SECONDARY threshold = > 500 us (reported beside it, same treatment). For each dataset: wake count, events above 500, 1000, 1500, 2000 us, p50, p99, p99.9, max, the rate per 100000 wakes with an exact Poisson 95% interval.
 Rate ratios: for two datasets with event counts k1, k2 and exposures n1, n2 (wakes), give the rate ratio r1/r2 with an exact 95% interval from the conditional binomial: p = k1/(k1+k2) with a Clopper-Pearson interval, ratio = (p/(1-p)) * (n2/n1). If k1+k2 = 0 or k2 = 0, state "not estimable" and give the bound that the data allow. Implement with the standard library and test against known values.

DECISION BOUNDARIES (replaces R1 to R5; write verbatim into docs/VEHICLE_HARNESS.md before any run; they must not be changed afterwards)
 For every comparison report the actual rates, the rate ratio and the intervals. Then classify each comparison by these numerical boundaries only (no "met / not met" wording):
 - Idle-wake hypothesis, comparison A1s against the harness (A8 R-A, A8b H-3n, A8b H-3s, each separately, same threshold and metric definition, state any difference in the definition): SUPPORTED if the A1s rate interval overlaps or lies above the harness rate interval (the probe, which does no work, shows at least as much tail as the harness); CONTRADICTED if the upper bound of the A1s interval is below the lower bound of the harness interval; otherwise INCONCLUSIVE.
 - W-B vs W-A1s: "keep-hot REDUCES the tail" only if the W-B interval lies entirely below the W-A1s interval; "keep-hot does NOT reduce it" only if the W-B interval overlaps or lies above; if either group is underpowered, INCONCLUSIVE.
 - W-C vs W-A1s: same rule for 1:1 pinning.
 - W-A1s vs W-A1n: same rule for the sampler effect.
 UNDERPOWERED rule: APPLIED SEPARATELY to each dataset and threshold. A dataset with fewer than 10 events above the threshold is UNDERPOWERED for that threshold; any comparison that involves it is INCONCLUSIVE. NEVER combine sampler-on and sampler-off runs, or different guest CPUs, to reach 10 events. If the primary dataset W-A1s is underpowered at 1000 us, report it honestly and recommend (do not run) how many additional runs the observed rate would need.
 The evidence statement for the hypothesis is limited to: supports, contradicts, or inconclusive, with the numbers. Causes stay [UNVERIFIED].

**Recorded before the runs** (`results/logs/a8c-progress.txt`, "RULES WRITTEN" line, with this file's sha256 at that moment).

### 13.2 Instruments and runs (A8c)

- **vCPU mapping** (`scripts/vcpu-map.py`, logic `scripts/lib/vcpumap.py`): QEMU uses KVM (`--enable-kvm`; the process holds `kvm-vcpu:0..3` descriptors), `-smp 4`. Every QEMU thread is named `qemu-system-x86`, so the names do not carry the vCPU index. A FIFO 5 spinner pinned in turn to each guest CPU for 10 s, twice. Observed mapping, guest CPU → QEMU tid: 0 → 6137, 1 → 6139, 2 → 6140, 3 → 6141, the same in both repeats (`results/qnx/a8c/vcpu-map.json`). It is valid only for QEMU pid 6131 with start time 17344; it can change after a restart.
- **wakeprobe** (`vehicle/diag/wakeprobe.c`, logic `vehicle/diag/wp_logic.c`): FIFO 60 on one guest CPU (read back). It sleeps on an absolute 10 ms schedule via `bvq_sleep_until_us`, which is `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)`, and does no work. It records lateness = `bvq_now_us()` − target. This is lka_steer's definition (`vehicle/lka_steer/lka_steer.c:119-121`; `scripts/analyze-harness.py:206`, `ts_us − release_us`).
- **spinhot** (`vehicle/diag/spinhot.c`): spins at FIFO 1 on the same CPU so that vCPU never halts. It stops on a signal and has a safety bound of duration + 60 s (`config/wake.json`). Diagnostic only.
- **Runs** (`scripts/run-wake.sh`, `config/wake.json`): 120 s and 12000 wakes each. Every run has TIMING-READY before and after, the target checked clean, and the output checked by sha256.
- **W-C (variant V-A):** `taskset -pc` per vCPU tid, mapping guest CPU k to host CPU 0, 2, 4, 6 respectively; this needs no sudo. Every TID's `Cpus_allowed_list` is read back and stored in `results/raw/a8c/<run>/variant-readback.txt`. The standard pinning is restored by `scripts/pin-qemu.sh` after each run (also from a trap) and verified TIMING-READY.
- **Order:** n, s, n, s, n, s, then A2, A3, B ×3, C ×3 (`results/logs/a8c-runs-sequence.txt`). All 14 of 14 runs are valid (`results/qnx/a8c/summary.json` → `runs[].validity`).

### 13.3 Results (numbers from `results/qnx/a8c/summary.json`, generated by `scripts/analyze-wake.py`)

| dataset | runs | wakes | >500 | >1000 | >1500 | >2000 | p50 | p99 | p99.9 | max | rate >1000 per 100k [95 %] |
|---|---|---|---|---|---|---|---|---|---|---|---|
| A1n | 3 | 36000 | 36000 | 37 | 18 | 3 | 729 | 810 | 1041 | 3410 | 102.78 [72.37, 141.67] |
| A1s | 3 | 36000 | 36000 | 8 | 2 | 2 | 737 | 816 | 847 | 5834 | 22.22 [9.59, 43.79] |
| A2 | 1 | 12000 | 12000 | 3 | 3 | 0 | 786 | 850 | 893 | 1964 | 25.00 [5.16, 73.06] |
| A3 | 1 | 12000 | 12000 | 2 | 0 | 0 | 800 | 866 | 902 | 1112 | 16.67 [2.02, 60.21] |
| B | 3 | 36000 | 36000 | 3 | 0 | 0 | 653 | 675 | 679 | 1204 | 8.33 [1.72, 24.35] |
| C | 3 | 36000 | 36000 | 53 | 36 | 26 | 878 | 943 | 1465 | 3647 | 147.22 [110.28, 192.57] |
| A8 R-A | 3 | 18000 | 26 | 8 | 5 | 4 | 272 | 409 | 514 | 2912 | 44.44 [19.19, 87.57] |
| A8b H-3n | 3 | 18000 | 6 | 2 | 2 | 1 | 238 | 361 | 446 | 2207 | 11.11 [1.35, 40.14] |
| A8b H-3s | 3 | 18000 | 7 | 5 | 0 | 0 | 248 | 353 | 426 | 1347 | 27.78 [9.02, 64.82] |

Per run (µs):

| run | condition | guest CPU | wakes | >500 | >1000 | >1500 | >2000 | p50 | p99 | p99.9 | max |
|---|---|---|---|---|---|---|---|---|---|---|---|
| a8c-WA1n-20261203T145250 | A1n | 1 | 12000 | 12000 | 30 | 14 | 3 | 690 | 789 | 1551 | 3410 |
| a8c-WA1n-20261203T145656 | A1n | 1 | 12000 | 12000 | 4 | 3 | 0 | 733 | 788 | 836 | 1783 |
| a8c-WA1n-20261203T150102 | A1n | 1 | 12000 | 12000 | 3 | 1 | 0 | 766 | 821 | 865 | 1627 |
| a8c-WA1s-20261203T145453 | A1s | 1 | 12000 | 12000 | 6 | 1 | 1 | 701 | 771 | 850 | 5834 |
| a8c-WA1s-20261203T145859 | A1s | 1 | 12000 | 12000 | 0 | 0 | 0 | 740 | 799 | 825 | 877 |
| a8c-WA1s-20261203T150305 | A1s | 1 | 12000 | 12000 | 2 | 1 | 1 | 771 | 831 | 850 | 2035 |
| a8c-WA2-20261203T150508 | A2 | 2 | 12000 | 12000 | 3 | 3 | 0 | 786 | 850 | 893 | 1964 |
| a8c-WA3-20261203T150712 | A3 | 3 | 12000 | 12000 | 2 | 0 | 0 | 800 | 866 | 902 | 1112 |
| a8c-WB-20261203T150916 | B | 1 | 12000 | 12000 | 0 | 0 | 0 | 637 | 649 | 667 | 686 |
| a8c-WB-20261203T151120 | B | 1 | 12000 | 12000 | 0 | 0 | 0 | 653 | 663 | 681 | 745 |
| a8c-WB-20261203T151325 | B | 1 | 12000 | 12000 | 3 | 0 | 0 | 668 | 675 | 680 | 1204 |
| a8c-WC-20261203T151529 | C | 1 | 12000 | 12000 | 10 | 7 | 5 | 861 | 926 | 964 | 3539 |
| a8c-WC-20261203T151734 | C | 1 | 12000 | 12000 | 23 | 16 | 11 | 876 | 942 | 1885 | 3647 |
| a8c-WC-20261203T151938 | C | 1 | 12000 | 12000 | 20 | 13 | 10 | 894 | 954 | 1703 | 3103 |

Host, per QEMU vCPU thread (E-H; min–max over the dataset's runs; reported only, not used in any classification):

| dataset | guest CPU (tid) | run_delay ms/s | max run_delay ms per 100 ms | migrations | non-voluntary cs/s |
|---|---|---|---|---|---|
| A1n | no host sampler in this condition | | | | |
| A1s | 0 (6137) | 0.029–0.038 | 0.115–0.28 | 32–92 | 0.01–0.07 |
| A1s | 1 (6139) | 0.142–0.23 | 0.275–5.254 | 64–177 | 0.01–0.07 |
| A1s | 2 (6140) | 0.006–0.029 | 0.086–2.831 | 21–60 | 0.01–0.02 |
| A1s | 3 (6141) | 0.006–0.01 | 0.134–0.271 | 37–48 | 0.0–0.02 |
| A2 | 0 (6137) | 0.042–0.042 | 0.147–0.147 | 43–43 | 0.01–0.01 |
| A2 | 1 (6139) | 0.018–0.018 | 0.241–0.241 | 39–39 | 0.0–0.0 |
| A2 | 2 (6140) | 0.094–0.094 | 0.198–0.198 | 92–92 | 0.02–0.02 |
| A2 | 3 (6141) | 0.007–0.007 | 0.341–0.341 | 40–40 | 0.01–0.01 |
| A3 | 0 (6137) | 0.05–0.05 | 0.152–0.152 | 28–28 | 0.01–0.01 |
| A3 | 1 (6139) | 0.016–0.016 | 0.125–0.125 | 43–43 | 0.0–0.0 |
| A3 | 2 (6140) | 0.004–0.004 | 0.164–0.164 | 28–28 | 0.03–0.03 |
| A3 | 3 (6141) | 0.099–0.099 | 0.229–0.229 | 101–101 | 0.0–0.0 |
| B | 0 (6137) | 0.027–0.049 | 0.114–1.324 | 21–91 | 0.02–0.25 |
| B | 1 (6139) | 0.084–0.1 | 0.114–1.805 | 5–11 | 9.84–10.18 |
| B | 2 (6140) | 0.02–0.042 | 0.623–2.832 | 35–95 | 0.1–0.18 |
| B | 3 (6141) | 0.009–0.031 | 0.227–2.057 | 40–69 | 0.05–0.17 |
| C | 0 (6137) | 0.053–0.181 | 2.849–2.884 | 0–0 | 0.01–0.05 |
| C | 1 (6139) | 0.347–0.464 | 2.828–3.096 | 0–0 | 0.0–0.01 |
| C | 2 (6140) | 0.018–0.028 | 0.627–1.057 | 0–1 | 0.0–0.01 |
| C | 3 (6141) | 0.004–0.009 | 0.085–0.243 | 0–1 | 0.01–0.04 |

Host CPU frequency range seen by the sampler (kHz): A1s 396132–4400113; A2 395221–4400000; A3 399167–4400000; B 394708–4400264; C 396193–4400732.

**Classification by the pre-registered boundaries (§13.1)** (rates per 100000 wakes; exact Poisson 95 %; rate ratio from the conditional binomial):

| threshold | comparison | rate A | rate B | ratio A/B | classification |
|---|---|---|---|---|---|
| > 1000 µs (primary) | A1s vs A8 R-A | 22.22 [9.59, 43.79] | 44.44 [19.19, 87.57] | 0.500 [0.164, 1.528] | INCONCLUSIVE (underpowered) |
| > 1000 µs (primary) | A1s vs A8b H-3n | 22.22 [9.59, 43.79] | 11.11 [1.35, 40.14] | 2.000 [0.399, 19.333] | INCONCLUSIVE (underpowered) |
| > 1000 µs (primary) | A1s vs A8b H-3s | 22.22 [9.59, 43.79] | 27.78 [9.02, 64.82] | 0.800 [0.231, 3.108] | INCONCLUSIVE (underpowered) |
| > 1000 µs (primary) | A1s vs A1n | 22.22 [9.59, 43.79] | 102.78 [72.37, 141.67] | 0.216 [0.087, 0.472] | INCONCLUSIVE (underpowered) |
| > 1000 µs (primary) | B vs A1s | 8.33 [1.72, 24.35] | 22.22 [9.59, 43.79] | 0.375 [0.064, 1.562] | INCONCLUSIVE (underpowered) |
| > 1000 µs (primary) | C vs A1s | 147.22 [110.28, 192.57] | 22.22 [9.59, 43.79] | 6.625 [3.130, 16.135] | INCONCLUSIVE (underpowered) |
| > 500 µs (secondary) | A1s vs A8 R-A | 100000.00 [98969.64, 101038.41] | 144.44 [94.36, 211.64] | 692.308 [472.411, 1059.964] | SUPPORTED |
| > 500 µs (secondary) | A1s vs A8b H-3n | 100000.00 [98969.64, 101038.41] | 33.33 [12.23, 72.55] | 3000.000 [1378.175, 8175.324] | INCONCLUSIVE (underpowered) |
| > 500 µs (secondary) | A1s vs A8b H-3s | 100000.00 [98969.64, 101038.41] | 38.89 [15.64, 80.13] | 2571.429 [1247.906, 6396.224] | INCONCLUSIVE (underpowered) |
| > 500 µs (secondary) | A1s vs A1n | 100000.00 [98969.64, 101038.41] | 100000.00 [98969.64, 101038.41] | 1.000 [0.985, 1.015] | sampler does NOT reduce it |
| > 500 µs (secondary) | B vs A1s | 100000.00 [98969.64, 101038.41] | 100000.00 [98969.64, 101038.41] | 1.000 [0.985, 1.015] | keep-hot does NOT reduce it |
| > 500 µs (secondary) | C vs A1s | 100000.00 [98969.64, 101038.41] | 100000.00 [98969.64, 101038.41] | 1.000 [0.985, 1.015] | 1:1 pinning does NOT reduce it |

- **Primary threshold:** W-A1s is UNDERPOWERED, with 8 events in 36000 wakes. Every primary comparison is therefore INCONCLUSIVE. At the observed rate about 1 more W-A1s run would be needed (recommended, not run). The A8 R-A and A8b H-3n/H-3s harness sets are also underpowered at 1000 µs.
- **Secondary threshold:** every wakeprobe wake exceeded 500 µs. See §13.4: this is the drifting floor, not tail events, so the secondary classifications measure *when* a run happened.

### 13.4 Unplanned finding: the wake-lateness floor drifts with time (EXPLORATORY, post hoc; not pre-registered; no classification drawn from it)

- **OBSERVED (E-Q):** each run's minimum wake lateness (its floor) lies on one straight line in guest time across all 20 runs of this guest boot. That covers the A8c wakeprobe runs of every condition and the A8b H-3 harness runs.
  - Fit: floor = 9.609 + 0.122856 × t µs, with t in guest seconds; max |residual| 3.291 µs.
  - The slope is 0.122856 ppm, which is 1000 µs of drift every 8139.6 s.
  - The A8b H-3 harness runs had floors 98–184 µs; the A8c runs 512–711 µs.
  - Lateness above each run's own floor ("excess", per dataset; `exploratory.excess_by_dataset`):

| dataset | floors µs | excess p50 | p99 | p99.9 | max | excess >250 | >500 | >1000 |
|---|---|---|---|---|---|---|---|---|
| A1n | 512, 543, 571 | 185 | 254 | 529 | 2898 | 434 | 37 | 17 |
| A1s | 525, 556, 587 | 180 | 244 | 272 | 5309 | 242 | 7 | 2 |
| A2 | 602 | 184 | 248 | 291 | 1362 | 96 | 3 | 3 |
| A3 | 619 | 181 | 247 | 283 | 493 | 89 | 0 | 0 |
| A8 R-A | 221, 208, 192 | 64 | 201 | 304 | 2691 | 77 | 11 | 6 |
| A8b H-3n | 98, 137, 184 | 107 | 216 | 282 | 2023 | 51 | 4 | 2 |
| A8b H-3s | 106, 128, 146 | 111 | 231 | 296 | 1201 | 50 | 5 | 5 |
| B | 629, 645, 660 | 8 | 19 | 34 | 544 | 4 | 1 | 0 |
| C | 680, 694, 711 | 182 | 246 | 785 | 2953 | 267 | 44 | 32 |

- **SUPPORTED INFERENCE (floor):** an absolute expiry is serviced on the 1 ms tick (§12.2). The floor is therefore the phase between the tick and the 10 ms release grid on `CLOCK_MONOTONIC`, and that phase moves steadily. Lateness at a given threshold depends on when a run happens. The same disturbance crosses 1000 µs more easily on a high floor (A8c, C last) than on a low one (A8b). For that reason the pre-registered threshold comparisons between runs taken at different times (harness vs probe; C, which ran last, vs A1s) are confounded by time of run. The cause of the drift (the tick source against the clock behind `CLOCK_MONOTONIC`) is `[UNVERIFIED]`.
- **SUPPORTED INFERENCE (keep-hot):** with spinhot keeping the vCPU from halting (B), the excess p50 drops from 180–185 µs (A1s, A1n, A2, A3, C) to 8 µs. That is the typical cost of waking a halted vCPU, measured above the floor. Which part of the idle path (halt exit in KVM, host C-state, frequency) is responsible stays `[UNVERIFIED]`.
- **SUPPORTED INFERENCE (1:1 pinning):** with V-A (C), the vCPU threads stop migrating (0–1 migrations per thread per run). The guest CPU 1 thread's host run_delay rises to 0.347–0.464 ms/s (A1s 0.142–0.23), and C has more large excursions above its floor than A1s (excess > 500 µs: 44 vs 7). Pinning one vCPU to one core removes the host's freedom to run it elsewhere when that core is busy. This is exploratory only.
- **Harness vs probe:** the lka_steer excess p50 (A8 R-A 64, H-3n 107, H-3s 111 µs) is below the probe's (180–185 µs without keep-hot), even though both measure the same thing above their floors. `[UNVERIFIED]` why. One candidate is that the lka vCPU spends 1 ms of every 10 ms busy, so it halts less deeply.

### 13.5 Confounders

1. **The drifting floor (§13.4):** run time is a confounder of every threshold metric. The pre-registered rules did not foresee it.
2. **The host sampler** shares package power, heat and frequency with CPUs 0, 2, 4, 6.
3. **Spinners and the probe are not the harness:** the probe does no work, the harness runs gw and the plant on CPU 2, and harness runs are 6000 wakes against the probe's 12000.
4. **Order effects:** A1n and A1s alternate, but B and C ran after A2 and A3, i.e. on higher floors. A8 R-A comes from a different guest boot.
