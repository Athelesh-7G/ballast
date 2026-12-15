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
| `max_duration_s`, `attach_timeout_us`, `end_grace_us` | `run.*` | 63 s (60 s until A12: raised so one run holds 200 warm-up + 6000 measured cycles plus margin, plan §10.2), 5 s, 2 s | `[ASSUMPTION]` |
| `region_attach_timeout_us` (A8c) | `run.region_attach_timeout_ms` | 2 s | `[ASSUMPTION]` (Prompt 12 Task 3) |
| `lka_rec_cap`, `gw_rec_cap`, `plant_rec_cap` | derived by `a8-params.py` from `run.max_duration_s`, the periods and `run.record_margin` (1.2) | 7560, 7800, 84240 rows (63 s; 7200, 7440, 80640 at 60 s) | derived (one place) |
| (CSV row upper bounds) | `run.*_csv_row_max_bytes` | 192, 256, 224 B | `[ASSUMPTION]`; used only by the capacity check; measured maxima over the baseline set 156, 207, 208 B (`results/logs/a8-csv-rowlen.txt`) |

The run arguments `--run-id` and `--duration-s` come from `scripts/run-harness.sh`. vmode's mode comes from its command line.

### 1.2 Structural compile-time constants (`vehicle/common/bv_limits.h`)

| constant | value | reason |
|---|---|---|
| `BV_MAGIC`, `BV_LAYOUT_VERSION`, `BV_INIT_READY` | "VH8A", 1 (2 since A11: section 6 appended, §17), "READY" | identify the region and its layout, and mark completed initialisation; not tunable |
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
- **Five sections, one writer each (six since A11):**
  1. lka status: t0, period, last cycle, heartbeat, `cmd_lost`, `final_cycle`, `done`;
  2. the command ring (§4);
  3. plant state: `plant_ts_us`, e_y, e_ψ, s, v, δ applied, `plant_lag`, `lag_us`, mode, `mode_seq`, ė_y;
  4. actuator state: applied δ, `fn_state`, last cycle, gw pid/chid, totals;
  5. mode request (vmode only);
  6. (A11, layout version 2, appended after the ring so no existing offset moved) `mirror_ctl` status: t0, period, last cycle, heartbeat, last release/completion/response, cumulative late/warn, state (§17).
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
- The gw keeps checking freshness, because the commands still come.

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

## 14. Platform-noise variants (A8d)

### 14.1 Pre-registration (copied verbatim from Prompt 13 Task 5; written before any A8d run; not to be changed afterwards)

Datasets (every run: wakeprobe on guest CPU 1 at FIFO 60, 10 ms absolute timer, 120 s = 12000 wakes, standard pinning unless stated, host sampler OFF unless stated; only the idle-state snapshot is taken):
- N0a: baseline, 3 runs, FIRST. N0b: baseline, 3 runs, LAST. N0 = N0a plus N0b, used only if N0a and N0b agree (their primary-metric Poisson intervals overlap); otherwise the session is declared UNSTABLE and every comparison below is INCONCLUSIVE.
- S1: host sampler ON (scripts/host-sampler.py as in A8c), 3 runs (replicates A1s on the floor-adjusted metric).
- K0: keep-hot (spinhot at FIFO 1 on guest CPU 1 beside the probe), sampler OFF, 3 runs.
- T1: guest tick set with tickset to 100 us, sampler OFF, 3 runs; restore the 1 ms tick afterwards and verify.
- Q1: host C-state limit, sampler OFF, 3 runs (sudo step by me, below).
- P1: host frequency floor, sampler OFF, 3 runs (sudo step by me, below).
Run order: N0a, S1, K0, T1, Q1, P1, N0b.
Comparisons (the only ones allowed): S1, K0, T1, Q1 and P1 each against N0 on the PRIMARY metric (excess > 500 us); the secondary thresholds are reported beside it with the same treatment. Never pool different datasets.
Classification by numerical boundaries only (no "met / not met" wording), per comparison: DECREASES if the variant's rate interval lies entirely below N0's; INCREASES if entirely above; NO DETECTABLE DIFFERENCE if the intervals overlap and both datasets have 10 or more events; otherwise INCONCLUSIVE (overlapping intervals with fewer than 10 events in either dataset, or an UNSTABLE session). Disjoint intervals are classified whatever the event count.
Additional pre-registered observations (no classification): for T1 the floors and the floor slope; for Q1 the deep-state usage deltas (a Q1 run is INVALID unless the deep-state usage counters of host CPUs 0-7 did not increase during the run); for P1 the frequency range during the run; for every dataset the host deep-state residency per run beside the event counts (observational only, no causal claim from a correlation of 3 runs).
The evidence statements allowed per hypothesis are only: supported, contradicted or inconclusive, with the numbers. Causes stay [UNVERIFIED].

**Not part of the verbatim text; fixed before the first run (Claude Code):**
- T1 cannot be run. `tickset` was tested before this pre-registration: the guest refused `ClockPeriod(CLOCK_REALTIME, set)` with errno 48 (Not supported), both for 100000 ns and for the current 1000000 ns; the tick read back as 1000000 ns (`results/logs/a8d-tickset-functional.txt`). T1 is reported as NOT RUN, with no classification.
- Analysis conventions are in `config/wake-a8d.json`, whose sha256 is logged with this section:
  - floor = minimum lateness of the run; excess = lateness − floor;
  - counts are strictly above the threshold;
  - exact Poisson 95 % intervals, compared strictly (touching intervals count as overlapping);
  - deep states = idle states with latency > 0;
  - every run needs: an idle precheck (two snapshots 2 s apart; deep-state usage must rise, or stay flat for Q1), `min_perf_pct` read back equal to the condition's value (P1 100, all others the baseline), and the guest tick read back as 1 ms.
- Mapping of a classification to the evidence statement for the hypotheses below:
  - DECREASES → supported;
  - NO DETECTABLE DIFFERENCE or INCREASES → contradicted;
  - INCONCLUSIVE or NOT RUN → inconclusive.
- The hypotheses:
  - the tail comes from host idle states (Q1);
  - the tail comes from low host core frequency (P1);
  - the floor shrinks with a finer guest tick (T1).
- S1 and K0 are reported with the same classification; they carry no hypothesis of their own.
- P1 "frequency range during the run" can only come from the start and end snapshots, because a periodic sampler is excluded.

**Recorded before the runs** (`results/logs/a8d-progress.txt`, "PRE-REGISTERED" line, with this file's sha256 at that moment, the sha256 of the §14.1 text and that of `config/wake-a8d.json`).

### 14.2 Runs (A8d)

- **Tools:** `wakeprobe` and `spinhot` unchanged from A8c (same sha256, `scripts/build-wake.sh a8d`); `tickset` (`vehicle/diag/tickset.c`, logic `vehicle/diag/ts_logic.c`); host snapshots `scripts/host-idle-snapshot.py` (cpuidle usage/time per state, `scaling_cur_freq`, thermal zones, CPUs 0-7), taken by `scripts/run-wake.sh --study a8d` before (idle precheck pair and start) and after every run.
- **Order** (`results/logs/a8d-runs-sequence.txt`): N0a, S1, K0, T1, Q1, P1, N0b; 18 runs, 18 valid (`results/qnx/a8d/summary.json` → `runs[].validity`). Every run: TIMING-READY before and after, guest boot id, guest `CLOCK_MONOTONIC` at the first target, host idle snapshot pair, temperatures and variant tag.
- **T1 NOT RUN:** `guest refused the tick change: ClockPeriod(CLOCK_REALTIME, set) returned -1 errno 48 (Not supported) for 100000 ns and for 1000000 ns; readback stayed 1000000 ns (results/logs/a8d-tickset-functional.txt)`.

Per run (excess on each run's own minimum, as pre-registered; host columns E-H, start/end snapshots, observational only):

| run | condition | valid | guest first target s | floor µs | excess >250 | >500 | >1000 | abs >1000 | excess p50 | p99 | p99.9 | max | min_perf_pct | deep-state entries CPUs 0-7 | deep time fraction CPUs 0,2,4,6 | max temp °C start/end |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| a8d-WN0a-20261203T155414 | N0a | valid | 7769.38 | 966 | 70 | 6 | 3 | 10909 | 151 | 239 | 316 | 2301 | 10 | 389163 | 0.9503 | 66/72 |
| a8d-WN0a-20261203T155619 | N0a | valid | 7894.21 | 982 | 101 | 4 | 2 | 11542 | 170 | 248 | 306 | 2191 | 10 | 218536 | 0.9709 | 63/70 |
| a8d-WN0a-20261203T155824 | N0a | valid | 8019.05 | 8 | 10543 | 10532 | 10368 | 10520 | 1157 | 1231 | 1287 | 3047 | 10 | 146733 | 0.9758 | 69/64 |
| a8d-WS1-20261203T160029 | S1 | valid | 8144.85 | 12 | 46 | 12 | 9 | 9 | 74 | 227 | 426 | 3013 | 10 | 664780 | 0.8686 | 66/74 |
| a8d-WS1-20261203T160234 | S1 | valid | 8270.75 | 26 | 23 | 4 | 3 | 3 | 67 | 194 | 278 | 2996 | 10 | 775681 | 0.8615 | 75/76 |
| a8d-WS1-20261203T160440 | S1 | valid | 8396.7 | 43 | 76 | 11 | 11 | 11 | 132 | 240 | 350 | 2873 | 10 | 363974 | 0.9348 | 75/70 |
| a8d-WK0-20261203T160646 | K0 | valid | 8522.57 | 54 | 0 | 0 | 0 | 0 | 8 | 16 | 20 | 29 | 10 | 98093 | 0.7388 | 71/74 |
| a8d-WK0-20261203T160852 | K0 | valid | 8648.34 | 70 | 0 | 0 | 0 | 0 | 8 | 15 | 20 | 36 | 10 | 115580 | 0.7409 | 74/74 |
| a8d-WK0-20261203T161057 | K0 | valid | 8774.12 | 85 | 0 | 0 | 0 | 0 | 8 | 16 | 20 | 58 | 10 | 84567 | 0.7411 | 70/70 |
| a8d-WQ1-20261203T161509 | Q1 | valid | 9025.09 | 117 | 1 | 0 | 0 | 0 | 9 | 23 | 34 | 304 | 10 | 0 | 0.0000 | 80/82 |
| a8d-WQ1-20261203T161714 | Q1 | valid | 9149.89 | 133 | 5 | 2 | 2 | 2 | 8 | 28 | 45 | 1232 | 10 | 0 | 0.0000 | 85/84 |
| a8d-WQ1-20261203T161919 | Q1 | valid | 9274.69 | 148 | 3 | 1 | 0 | 0 | 9 | 27 | 43 | 759 | 10 | 0 | 0.0000 | 85/86 |
| a8d-WP1-20261203T162517 | P1 | valid | 9632.97 | 193 | 91 | 0 | 0 | 0 | 171 | 246 | 295 | 442 | 100 | 225607 | 0.9708 | 72/65 |
| a8d-WP1-20261203T162721 | P1 | valid | 9757.73 | 211 | 88 | 4 | 3 | 3 | 173 | 246 | 313 | 4579 | 100 | 113245 | 0.9821 | 70/64 |
| a8d-WP1-20261203T162926 | P1 | valid | 9882.52 | 226 | 105 | 8 | 3 | 5 | 174 | 248 | 333 | 1341 | 100 | 97574 | 0.9852 | 65/63 |
| a8d-WN0b-20261203T163606 | N0b | valid | 10282.45 | 275 | 79 | 13 | 6 | 11 | 145 | 241 | 628 | 2996 | 10 | 338106 | 0.9321 | 69/61 |
| a8d-WN0b-20261203T163810 | N0b | valid | 10407.27 | 292 | 35 | 4 | 2 | 2 | 66 | 200 | 280 | 3024 | 10 | 690312 | 0.8619 | 70/69 |
| a8d-WN0b-20261203T164015 | N0b | valid | 10532.08 | 307 | 36 | 2 | 2 | 2 | 67 | 202 | 285 | 2409 | 10 | 743201 | 0.8642 | 68/72 |

### 14.3 Results as pre-registered (numbers from `results/qnx/a8d/summary.json`, generated by `scripts/analyze-wake.py --study a8d`)

Per dataset (valid runs; N0 = N0a + N0b; floor = each run's minimum lateness; rates per 100000 wakes with the exact Poisson 95 % interval):

| dataset | runs | wakes | floors µs | excess >250 | >500 | >1000 | abs >1000 | excess p50 | p99 | p99.9 | max | rate excess >500 [95 %] | rate excess >250 | rate excess >1000 | rate abs >1000 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| N0a | 3 | 36000 | 966, 982, 8 | 10714 | 10542 | 10373 | 32971 | 178 | 1217 | 1248 | 3047 | 29283.33 [28726.98, 29847.76] | 29761.11 [29200.21, 30330.08] | 28813.89 [28262.03, 29373.81] | 91586.11 [90600.17, 92580.11] |
| S1 | 3 | 36000 | 12, 26, 43 | 145 | 27 | 23 | 23 | 78 | 230 | 329 | 3013 | 75.00 [49.43, 109.12] | 402.78 [339.89, 473.93] | 63.89 [40.50, 95.86] | 63.89 [40.50, 95.86] |
| K0 | 3 | 36000 | 54, 70, 85 | 0 | 0 | 0 | 0 | 8 | 16 | 20 | 58 | 0.00 [0.00, 10.25] | 0.00 [0.00, 10.25] | 0.00 [0.00, 10.25] | 0.00 [0.00, 10.25] |
| T1 | 0 | | NOT RUN | | | | | | | | | | | | |
| Q1 | 3 | 36000 | 117, 133, 148 | 9 | 3 | 2 | 2 | 8 | 26 | 41 | 1232 | 8.33 [1.72, 24.35] | 25.00 [11.43, 47.46] | 5.56 [0.67, 20.07] | 5.56 [0.67, 20.07] |
| P1 | 3 | 36000 | 193, 211, 226 | 284 | 12 | 6 | 8 | 173 | 246 | 314 | 4579 | 33.33 [17.22, 58.23] | 788.89 [699.80, 886.18] | 16.67 [6.12, 36.28] | 22.22 [9.59, 43.79] |
| N0b | 3 | 36000 | 275, 292, 307 | 150 | 19 | 10 | 15 | 76 | 230 | 301 | 3024 | 52.78 [31.78, 82.42] | 416.67 [352.66, 488.94] | 27.78 [13.32, 51.08] | 41.67 [23.32, 68.72] |
| N0 | 6 | 72000 | 966, 982, 8, 275, 292, 307 | 10864 | 10561 | 10383 | 32986 | 140 | 1202 | 1241 | 3047 | 14668.06 [14389.62, 14950.52] | 15088.89 [14806.47, 15375.34] | 14420.83 [14144.77, 14700.93] | 45813.89 [45320.80, 46311.00] |

**Session stability (N0a vs N0b, primary):** N0a 29283.33 [28726.98, 29847.76], N0b 52.78 [31.78, 82.42] per 100k; intervals do not overlap: UNSTABLE (every comparison INCONCLUSIVE).

**Classification (pre-registered boundaries, §14.1):**

| threshold | comparison | variant rate [95 %] | N0 rate [95 %] | rate ratio variant/N0 [95 %] | classification |
|---|---|---|---|---|---|
| excess > 500 µs (PRIMARY) | S1 vs N0 | 75.00 [49.43, 109.12] | 14668.06 [14389.62, 14950.52] | 0.005 [0.003, 0.007] | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 500 µs (PRIMARY) | K0 vs N0 | 0.00 [0.00, 10.25] | 14668.06 [14389.62, 14950.52] | not estimable (k1 = 0); the data allow only the upper bound | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 500 µs (PRIMARY) | T1 vs N0 | | | | NOT RUN (guest refused the tick change: ClockPeriod(CLOCK_REALTIME, set) returned -1 errno 48 (Not supported) for 100000 ns and for 1000000 ns; readback stayed 1000000 ns (results/logs/a8d-tickset-functional.txt)) |
| excess > 500 µs (PRIMARY) | Q1 vs N0 | 8.33 [1.72, 24.35] | 14668.06 [14389.62, 14950.52] | 0.001 [0.000, 0.002] | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 500 µs (PRIMARY) | P1 vs N0 | 33.33 [17.22, 58.23] | 14668.06 [14389.62, 14950.52] | 0.002 [0.001, 0.004] | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 250 µs (secondary) | S1 vs N0 | 402.78 [339.89, 473.93] | 15088.89 [14806.47, 15375.34] | 0.027 [0.023, 0.031] | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 250 µs (secondary) | K0 vs N0 | 0.00 [0.00, 10.25] | 15088.89 [14806.47, 15375.34] | not estimable (k1 = 0); the data allow only the upper bound | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 250 µs (secondary) | T1 vs N0 | | | | NOT RUN (guest refused the tick change: ClockPeriod(CLOCK_REALTIME, set) returned -1 errno 48 (Not supported) for 100000 ns and for 1000000 ns; readback stayed 1000000 ns (results/logs/a8d-tickset-functional.txt)) |
| excess > 250 µs (secondary) | Q1 vs N0 | 25.00 [11.43, 47.46] | 15088.89 [14806.47, 15375.34] | 0.002 [0.001, 0.003] | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 250 µs (secondary) | P1 vs N0 | 788.89 [699.80, 886.18] | 15088.89 [14806.47, 15375.34] | 0.052 [0.046, 0.059] | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 1000 µs (secondary) | S1 vs N0 | 63.89 [40.50, 95.86] | 14420.83 [14144.77, 14700.93] | 0.004 [0.003, 0.007] | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 1000 µs (secondary) | K0 vs N0 | 0.00 [0.00, 10.25] | 14420.83 [14144.77, 14700.93] | not estimable (k1 = 0); the data allow only the upper bound | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 1000 µs (secondary) | T1 vs N0 | | | | NOT RUN (guest refused the tick change: ClockPeriod(CLOCK_REALTIME, set) returned -1 errno 48 (Not supported) for 100000 ns and for 1000000 ns; readback stayed 1000000 ns (results/logs/a8d-tickset-functional.txt)) |
| excess > 1000 µs (secondary) | Q1 vs N0 | 5.56 [0.67, 20.07] | 14420.83 [14144.77, 14700.93] | 0.000 [0.000, 0.001] | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |
| excess > 1000 µs (secondary) | P1 vs N0 | 16.67 [6.12, 36.28] | 14420.83 [14144.77, 14700.93] | 0.001 [0.000, 0.003] | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) |

### 14.4 DEVIATION (POST HOC, not pre-registered; user decision 2026-12-03): runs split at a tick-phase wrap

POST HOC, not pre-registered (user decision 2026-12-03): a run is split where the 1 ms tick phase wraps (floor drop > 500 µs, confirmed by the median of the next 100 wakes); each part uses its own floor; each part's floor is checked against the A8c line allowing whole 1000 µs wraps

| run | part | wakes | first target s | part floor µs | A8c line µs | wraps | line − 1000 × wraps µs | residual µs |
|---|---|---|---|---|---|---|---|---|
| a8d-WK0-20261203T160646 | 1 of 1 | 0–11999 | 8522.57 | 54 | 1056.658 | 1 | 56.658 | -2.658 |
| a8d-WK0-20261203T160852 | 1 of 1 | 0–11999 | 8648.34 | 70 | 1072.109 | 1 | 72.109 | -2.109 |
| a8d-WK0-20261203T161057 | 1 of 1 | 0–11999 | 8774.12 | 85 | 1087.562 | 1 | 87.562 | -2.562 |
| a8d-WN0a-20261203T155414 | 1 of 1 | 0–11999 | 7769.38 | 966 | 964.124 | 0 | 964.124 | 1.876 |
| a8d-WN0a-20261203T155619 | 1 of 1 | 0–11999 | 7894.21 | 982 | 979.46 | 0 | 979.46 | 2.54 |
| a8d-WN0a-20261203T155824 | 1 of 2 | 0–10531 | 8019.05 | 994 | 994.797 | 0 | 994.797 | -0.797 |
| a8d-WN0a-20261203T155824 | 2 of 2 | 10532–11999 | 8124.37 | 8 | 1007.737 | 1 | 7.737 | 0.263 |
| a8d-WN0b-20261203T163606 | 1 of 1 | 0–11999 | 10282.45 | 275 | 1272.87 | 1 | 272.87 | 2.13 |
| a8d-WN0b-20261203T163810 | 1 of 1 | 0–11999 | 10407.27 | 292 | 1288.205 | 1 | 288.205 | 3.795 |
| a8d-WN0b-20261203T164015 | 1 of 1 | 0–11999 | 10532.08 | 307 | 1303.538 | 1 | 303.538 | 3.462 |
| a8d-WP1-20261203T162517 | 1 of 1 | 0–11999 | 9632.97 | 193 | 1193.077 | 1 | 193.077 | -0.077 |
| a8d-WP1-20261203T162721 | 1 of 1 | 0–11999 | 9757.73 | 211 | 1208.405 | 1 | 208.405 | 2.595 |
| a8d-WP1-20261203T162926 | 1 of 1 | 0–11999 | 9882.52 | 226 | 1223.736 | 1 | 223.736 | 2.264 |
| a8d-WQ1-20261203T161509 | 1 of 1 | 0–11999 | 9025.09 | 117 | 1118.395 | 1 | 118.395 | -1.395 |
| a8d-WQ1-20261203T161714 | 1 of 1 | 0–11999 | 9149.89 | 133 | 1133.728 | 1 | 133.728 | -0.728 |
| a8d-WQ1-20261203T161919 | 1 of 1 | 0–11999 | 9274.69 | 148 | 1149.06 | 1 | 149.06 | -1.06 |
| a8d-WS1-20261203T160029 | 1 of 1 | 0–11999 | 8144.85 | 12 | 1010.253 | 1 | 10.253 | 1.747 |
| a8d-WS1-20261203T160234 | 1 of 1 | 0–11999 | 8270.75 | 26 | 1025.72 | 1 | 25.72 | 0.28 |
| a8d-WS1-20261203T160440 | 1 of 1 | 0–11999 | 8396.7 | 43 | 1041.194 | 1 | 41.194 | 1.806 |

Every part's floor lies within 3.795 µs of the A8c line once whole 1000 µs wraps are allowed (19 parts).

| dataset (deviation) | runs | split runs | wakes | part floors µs | excess >250 | >500 | >1000 | abs >1000 | excess p50 | p99 | p99.9 | max | rate excess >500 [95 %] | rate excess >250 | rate excess >1000 | rate abs >1000 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| N0a | 3 | a8d-WN0a-20261203T155824 | 36000 | 966, 982, 994, 8 | 262 | 16 | 9 | 32971 | 168 | 245 | 309 | 2301 | 44.44 [25.40, 72.17] | 727.78 [642.31, 821.45] | 25.00 [11.43, 47.46] | 91586.11 [90600.17, 92580.11] |
| S1 | 3 | none | 36000 | 12, 26, 43 | 145 | 27 | 23 | 23 | 78 | 230 | 329 | 3013 | 75.00 [49.43, 109.12] | 402.78 [339.89, 473.93] | 63.89 [40.50, 95.86] | 63.89 [40.50, 95.86] |
| K0 | 3 | none | 36000 | 54, 70, 85 | 0 | 0 | 0 | 0 | 8 | 16 | 20 | 58 | 0.00 [0.00, 10.25] | 0.00 [0.00, 10.25] | 0.00 [0.00, 10.25] | 0.00 [0.00, 10.25] |
| T1 | 0 | | | NOT RUN | | | | | | | | | | | | |
| Q1 | 3 | none | 36000 | 117, 133, 148 | 9 | 3 | 2 | 2 | 8 | 26 | 41 | 1232 | 8.33 [1.72, 24.35] | 25.00 [11.43, 47.46] | 5.56 [0.67, 20.07] | 5.56 [0.67, 20.07] |
| P1 | 3 | none | 36000 | 193, 211, 226 | 284 | 12 | 6 | 8 | 173 | 246 | 314 | 4579 | 33.33 [17.22, 58.23] | 788.89 [699.80, 886.18] | 16.67 [6.12, 36.28] | 22.22 [9.59, 43.79] |
| N0b | 3 | none | 36000 | 275, 292, 307 | 150 | 19 | 10 | 15 | 76 | 230 | 301 | 3024 | 52.78 [31.78, 82.42] | 416.67 [352.66, 488.94] | 27.78 [13.32, 51.08] | 41.67 [23.32, 68.72] |
| N0 | 6 | a8d-WN0a-20261203T155824 | 72000 | 966, 982, 994, 8, 275, 292, 307 | 412 | 35 | 19 | 32986 | 133 | 240 | 308 | 3024 | 48.61 [33.86, 67.61] | 572.22 [518.30, 630.24] | 26.39 [15.89, 41.21] | 45813.89 [45320.80, 46311.00] |

**Deviation session stability (N0a vs N0b, primary, post hoc):** N0a 44.44 [25.40, 72.17], N0b 52.78 [31.78, 82.42] per 100k; intervals overlap: STABLE.

| threshold | comparison (deviation) | variant rate [95 %] | N0 rate [95 %] | rate ratio variant/N0 [95 %] | classification (same boundaries, post hoc) |
|---|---|---|---|---|---|
| excess > 500 µs (PRIMARY) | S1 vs N0 | 75.00 [49.43, 109.12] | 48.61 [33.86, 67.61] | 1.543 [0.898, 2.623] | NO DETECTABLE DIFFERENCE |
| excess > 500 µs (PRIMARY) | K0 vs N0 | 0.00 [0.00, 10.25] | 48.61 [33.86, 67.61] | not estimable (k1 = 0); the data allow only the upper bound | DECREASES |
| excess > 500 µs (PRIMARY) | T1 vs N0 | | | | NOT RUN (guest refused the tick change: ClockPeriod(CLOCK_REALTIME, set) returned -1 errno 48 (Not supported) for 100000 ns and for 1000000 ns; readback stayed 1000000 ns (results/logs/a8d-tickset-functional.txt)) |
| excess > 500 µs (PRIMARY) | Q1 vs N0 | 8.33 [1.72, 24.35] | 48.61 [33.86, 67.61] | 0.171 [0.034, 0.544] | DECREASES |
| excess > 500 µs (PRIMARY) | P1 vs N0 | 33.33 [17.22, 58.23] | 48.61 [33.86, 67.61] | 0.686 [0.324, 1.353] | NO DETECTABLE DIFFERENCE |
| excess > 250 µs (secondary) | S1 vs N0 | 402.78 [339.89, 473.93] | 572.22 [518.30, 630.24] | 0.704 [0.578, 0.853] | DECREASES |
| excess > 250 µs (secondary) | K0 vs N0 | 0.00 [0.00, 10.25] | 572.22 [518.30, 630.24] | not estimable (k1 = 0); the data allow only the upper bound | DECREASES |
| excess > 250 µs (secondary) | T1 vs N0 | | | | NOT RUN (guest refused the tick change: ClockPeriod(CLOCK_REALTIME, set) returned -1 errno 48 (Not supported) for 100000 ns and for 1000000 ns; readback stayed 1000000 ns (results/logs/a8d-tickset-functional.txt)) |
| excess > 250 µs (secondary) | Q1 vs N0 | 25.00 [11.43, 47.46] | 572.22 [518.30, 630.24] | 0.044 [0.020, 0.084] | DECREASES |
| excess > 250 µs (secondary) | P1 vs N0 | 788.89 [699.80, 886.18] | 572.22 [518.30, 630.24] | 1.379 [1.181, 1.608] | INCREASES |
| excess > 1000 µs (secondary) | S1 vs N0 | 63.89 [40.50, 95.86] | 26.39 [15.89, 41.21] | 2.421 [1.261, 4.701] | NO DETECTABLE DIFFERENCE |
| excess > 1000 µs (secondary) | K0 vs N0 | 0.00 [0.00, 10.25] | 26.39 [15.89, 41.21] | not estimable (k1 = 0); the data allow only the upper bound | DECREASES |
| excess > 1000 µs (secondary) | T1 vs N0 | | | | NOT RUN (guest refused the tick change: ClockPeriod(CLOCK_REALTIME, set) returned -1 errno 48 (Not supported) for 100000 ns and for 1000000 ns; readback stayed 1000000 ns (results/logs/a8d-tickset-functional.txt)) |
| excess > 1000 µs (secondary) | Q1 vs N0 | 5.56 [0.67, 20.07] | 26.39 [15.89, 41.21] | 0.211 [0.024, 0.873] | INCONCLUSIVE (overlapping intervals, fewer than 10 events in a dataset) |
| excess > 1000 µs (secondary) | P1 vs N0 | 16.67 [6.12, 36.28] | 26.39 [15.89, 41.21] | 0.632 [0.206, 1.645] | INCONCLUSIVE (overlapping intervals, fewer than 10 events in a dataset) |

### 14.5 Floor line and guest tick

- **A8c line** (read from `results/qnx/a8c/summary.json`): floor = 9.609 + 0.122856 × t µs (20 points, max \|residual\| 3.291 µs).
- **Refit as pre-registered** (A8c points plus the A8d run minima, 1 ms tick, boot `dfcaefeb06093e6fbd4805558676ad33`): floor = 433.004 + -0.012556 × t µs, 38 points, max \|residual\| 648.117 µs. Excluded runs: none. The A8d run minima are the tick phase modulo 1000 µs, so a straight line through raw minima breaks at a wrap; this refit is reported as pre-registered and not interpreted.
- **Refit, deviation (post hoc, unwrapped):** floor = 9.129 + 0.122979 × t µs, 39 points, max \|residual\| 3.434 µs, 8131.5 s per 1000 µs (A8c points plus every A8d part (1 ms tick, this boot) with floor + 1000 x wraps, wraps from line_check).
- **Guest tick (T1):** tickset mode=set requested_nsec=100000 old_nsec=1000000 new_nsec=1000000 getres_before_ns=1000000 getres_after_ns=1000000 set_rc=-1 set_errno=48 (Not supported) verdict=REFUSED

| A8d run | guest first target s | floor µs | A8c line predicts µs | residual µs (pre-registered, no wrap allowance) |
|---|---|---|---|---|
| a8d-WN0a-20261203T155414 | 7769.38 | 966 | 964.124 | 1.876 |
| a8d-WN0a-20261203T155619 | 7894.21 | 982 | 979.46 | 2.54 |
| a8d-WN0a-20261203T155824 | 8019.05 | 8 | 994.797 | -986.797 |
| a8d-WS1-20261203T160029 | 8144.85 | 12 | 1010.253 | -998.253 |
| a8d-WS1-20261203T160234 | 8270.75 | 26 | 1025.72 | -999.72 |
| a8d-WS1-20261203T160440 | 8396.7 | 43 | 1041.194 | -998.194 |
| a8d-WK0-20261203T160646 | 8522.57 | 54 | 1056.658 | -1002.658 |
| a8d-WK0-20261203T160852 | 8648.34 | 70 | 1072.109 | -1002.109 |
| a8d-WK0-20261203T161057 | 8774.12 | 85 | 1087.562 | -1002.562 |
| a8d-WQ1-20261203T161509 | 9025.09 | 117 | 1118.395 | -1001.395 |
| a8d-WQ1-20261203T161714 | 9149.89 | 133 | 1133.728 | -1000.728 |
| a8d-WQ1-20261203T161919 | 9274.69 | 148 | 1149.06 | -1001.06 |
| a8d-WP1-20261203T162517 | 9632.97 | 193 | 1193.077 | -1000.077 |
| a8d-WP1-20261203T162721 | 9757.73 | 211 | 1208.405 | -997.405 |
| a8d-WP1-20261203T162926 | 9882.52 | 226 | 1223.736 | -997.736 |
| a8d-WN0b-20261203T163606 | 10282.45 | 275 | 1272.87 | -997.87 |
| a8d-WN0b-20261203T163810 | 10407.27 | 292 | 1288.205 | -996.205 |
| a8d-WN0b-20261203T164015 | 10532.08 | 307 | 1303.538 | -996.538 |

### 14.6 Host idle states, frequency and temperature (E-H; start and end snapshots only; observational)

| condition | runs | deep-state entries CPUs 0-7 per run | deep time fraction CPUs 0,2,4,6 (mean per run) | `scaling_cur_freq` CPUs 0,2,4,6 at snapshots kHz | max zone temperature °C (start and end) |
|---|---|---|---|---|---|
| N0a | 3 | 389163, 218536, 146733 | 0.9503, 0.9709, 0.9758 | 392494–4400000 | 63–72 |
| S1 | 3 | 664780, 775681, 363974 | 0.8686, 0.8615, 0.9348 | 400160–4408943 | 66–76 |
| K0 | 3 | 98093, 115580, 84567 | 0.7388, 0.7409, 0.7411 | 399970–4400000 | 70–74 |
| T1 | 0 | NOT RUN | | | |
| Q1 | 3 | 0, 0, 0 | 0.0000, 0.0000, 0.0000 | 3943546–4100041 | 80–86 |
| P1 | 3 | 225607, 113245, 97574 | 0.9708, 0.9821, 0.9852 | 399884–4400044 | 63–72 |
| N0b | 3 | 338106, 690312, 743201 | 0.9321, 0.8619, 0.8642 | 485467–4400000 | 61–72 |

### 14.7 Offline harness floor table (EXPLORATORY; existing A8/A8b harness data; no new runs; no causal claim)

| set | run | boot | guest start s | floor (min lka wake lateness) µs | A8c line predicts µs | residual µs | warnings | e2e > warn_us | e2e p50 µs | e2e p99 µs |
|---|---|---|---|---|---|---|---|---|---|---|
| A8 R-A | `results/raw/a8/a8-RA-20261203T024202` | 2188701c | 4217.39 | 221 | n/a (other boot) | n/a | 2 | 2 | 1298 | 1465 |
| A8 R-A | `results/raw/a8/a8-RA-20261203T024315` | 2188701c | 4290.59 | 208 | n/a (other boot) | n/a | 1 | 1 | 1475 | 1641 |
| A8 R-A | `results/raw/a8/a8-RA-20261203T024428` | 2188701c | 4363.79 | 192 | n/a (other boot) | n/a | 2 | 2 | 1258 | 1418 |
| A8b H-3n | `results/raw/a8b/a8b-H3n-20261203T135702/harness` | dfcaefeb | 731.42 | 98 | 99.468 (in-sample) | -1.468 | 1 | 1 | 1338 | 1477 |
| A8b H-3n | `results/raw/a8b/a8b-H3n-20261203T140200/harness` | dfcaefeb | 1029.16 | 137 | 136.047 (in-sample) | 0.953 | 0 | 0 | 1237 | 1372 |
| A8b H-3n | `results/raw/a8b/a8b-H3n-20261203T140815/harness` | dfcaefeb | 1404.68 | 184 | 182.182 (in-sample) | 1.818 | 1 | 1 | 1229 | 1396 |
| A8b H-3s | `results/raw/a8b/a8b-H3s-20261203T135817/harness` | dfcaefeb | 806.8 | 106 | 108.729 (in-sample) | -2.729 | 0 | 0 | 1224 | 1342 |
| A8b H-3s | `results/raw/a8b/a8b-H3s-20261203T140044/harness` | dfcaefeb | 954.64 | 128 | 126.892 (in-sample) | 1.108 | 0 | 0 | 1371 | 1519 |
| A8b H-3s | `results/raw/a8b/a8b-H3s-20261203T140314/harness` | dfcaefeb | 1104.6 | 146 | 145.316 (in-sample) | 0.684 | 0 | 0 | 1252 | 1365 |

`warn_us` = 3000 µs (`config/wake-a8d.json`). The harness floors are the same tick-phase quantity as the probe floors; this table only places them on the line.

### 14.8 Interpretation (three levels kept apart)

**Evidence statements for the pre-registered hypotheses (mapping fixed in §14.1):**

| hypothesis | pre-registered result (primary) | evidence (pre-registered) | post-hoc deviation result (primary, same boundaries) | evidence under the same mapping (POST HOC, not pre-registered) |
|---|---|---|---|---|
| the tail comes from host idle states (Q1) | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) | inconclusive | DECREASES | supported |
| the tail comes from low host core frequency (P1) | INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) | inconclusive | NO DETECTABLE DIFFERENCE | contradicted |
| the floor shrinks with a finer guest tick (T1) | NOT RUN | inconclusive | NOT RUN | inconclusive |

S1 and K0 (no hypothesis): pre-registered INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap) / INCONCLUSIVE (UNSTABLE session: N0a and N0b intervals do not overlap); deviation (primary) S1 NO DETECTABLE DIFFERENCE, K0 DECREASES.

**OBSERVED (E-Q unless marked):**
- The pre-registered session check failed: N0a and N0b primary-metric intervals do not overlap (29283.33 [28726.98, 29847.76] vs 52.78 [31.78, 82.42] per 100k). In N0a run a8d-WN0a-20261203T155824 the tick phase wrapped during the run (floor 8 µs as the run minimum, while the part before the wrap sat at 994 µs), so the run minimum made almost every wake of that run count as excess. Every pre-registered comparison is therefore INCONCLUSIVE.
- With each run split at the wrap (post hoc, §14.4) N0a and N0b agree (44.44 [25.40, 72.17] vs 52.78 [31.78, 82.42] per 100k), and every part floor lies within 3.795 µs of the A8c line once whole 1000 µs wraps are allowed.
- Deviation, primary (excess > 500 µs per 100k): N0 48.61 [33.86, 67.61]; K0 0.00 [0.00, 10.25] (DECREASES); Q1 8.33 [1.72, 24.35] (DECREASES); S1 75.00 [49.43, 109.12] (NO DETECTABLE DIFFERENCE); P1 33.33 [17.22, 58.23] (NO DETECTABLE DIFFERENCE).
- Deviation, secondary: > 250 µs S1 DECREASES, K0 DECREASES, Q1 DECREASES, P1 INCREASES; > 1000 µs S1 NO DETECTABLE DIFFERENCE, K0 DECREASES, Q1 INCONCLUSIVE (overlapping intervals, fewer than 10 events in a dataset), P1 INCONCLUSIVE (overlapping intervals, fewer than 10 events in a dataset).
- Typical cost above the floor (excess p50 / p99.9 / max µs, deviation datasets): N0 133 / 308 / 3024; K0 8 / 20 / 58; Q1 8 / 41 / 1232; P1 173 / 314 / 4579; S1 78 / 329 / 3013.
- Q1 (E-H): deep-state entries of CPUs 0-7 during each run 0, 0, 0; max zone temperature 80–86 °C (limit 95 °C [ASSUMPTION]).
- P1 (E-H): `min_perf_pct` read back as 100 in every run, yet `scaling_cur_freq` of CPUs 0,2,4,6 at the start/end snapshots ranged 399884–4400044 kHz.
- Per run, outside K0 and Q1 (wrap-split run excluded), sorted by deep time fraction of CPUs 0,2,4,6 → excess p50 µs: S1 0.8615 → 67; N0b 0.8619 → 66; N0b 0.8642 → 67; S1 0.8686 → 74; N0b 0.9321 → 145; S1 0.9348 → 132; N0a 0.9503 → 151; P1 0.9708 → 171; N0a 0.9709 → 170; P1 0.9821 → 173; P1 0.9852 → 174. Observational only (§14.1: no causal claim from a correlation of runs).

**SUPPORTED INFERENCE (post hoc; rests on the deviation, not on the pre-registered result):**
- Keeping the vCPU from halting (K0) and keeping the host cores out of deep idle states (Q1) both remove most of the above-floor wake cost and the > 500 µs events in these runs; a higher host frequency floor (P1) and the host sampler (S1) do not reduce the primary rate. Together with A8c (§13.4) this points at the halted-vCPU wake path through host deep idle states as the main source of the typical cost and of most > 500 µs events here.
- The floor (tick phase) behaves as in A8c: it is predictable from guest time, modulo 1000 µs. A threshold on absolute lateness therefore depends on when a run happens; the floor-adjusted metric does not, as long as wraps inside a run are handled.

**[UNVERIFIED]:** which host idle state, or the KVM halt-exit path itself, causes the cost; whether P1 actually held a higher frequency while the vCPU ran (the snapshots are idle-time readings); why the excess p50 differs between runs of the same condition; why a few Q1 events above 500 µs remain; whether the drift of the tick phase comes from the tick source or the `CLOCK_MONOTONIC` source. T1 could not test the tick hypothesis (guest refused the change).

### 14.9 Confounders

1. **The wrap inside N0a run a8d-WN0a-20261203T155824** made the pre-registered run-minimum floor wrong for that run; the fix (split at the wrap) is post hoc.
2. **Order:** one fixed order (N0a, S1, K0, T1, Q1, P1, N0b); the floor drifts with time, and Q1 ran hotter than the other conditions (80–86 °C).
3. **Between-run spread** of the typical excess within one condition (per-run table, §14.2) is of the same size as some between-condition differences in p50.
4. **P1 frequency** is known only from start/end idle snapshots (no periodic sampler, by design).
5. **Probe ≠ harness:** the probe does no work; the harness rows in §14.7 are existing data from A8/A8b, not new runs under a variant.
6. **Three runs per dataset;** rates rest on few events (K0 0, Q1 3 at the primary threshold).


## 15. Keep-hot validation with the real harness (A8e)

### 15.1 Pre-registration (copied verbatim from Prompt 14 Task 3; written before any A8e run; not to be changed afterwards)

WRAP RULE (fixes the A8d weakness): for every run, split the sequence of wake latenesses into blocks of 100 consecutive wakes and take each block's minimum; a WRAP lies between two consecutive blocks whose minima differ by more than 500 us. The block in which the drop appears and the block before it are EXCLUDED from all event counts and from the exposure (report the number of excluded wakes per run); every segment between wraps uses its own floor = the minimum lateness within the segment; EXCESS = lateness - segment floor. Report the number of wraps found.
Datasets (harness R-A profile, 60 s = 6000 cycles per run, host sampler OFF, standard pinning):
- V0a: 2 runs, no keep-hot, FIRST. V0b: 2 runs, no keep-hot, LAST. V0 = V0a plus V0b, used only if their primary-metric Poisson intervals overlap; otherwise the session is UNSTABLE and the comparison is INCONCLUSIVE.
- V1: keep-hot spinners on guest CPUs 1, 2 and 3 (FIFO 1), 8 runs.
- W-K2 and W-K3 (EXPLORATORY, never pooled): wakeprobe (120 s) on guest CPU 2 and on guest CPU 3, each beside a keep-hot spinner on its own CPU, 1 run each.
- C-hot: the calibration probe under keep-hot (Task 2), 30 repetitions.
Run order: V0a, V1 (8), W-K2, W-K3, C-hot, V0b.
PRIMARY metric: events with lka wake lateness EXCESS > 500 us per 100000 cycles, with the exact Poisson 95% interval; secondary: EXCESS > 250 and > 1000 us; also absolute: LATE count, warnings, e2e percentiles.
Classification of V1 against V0 (numerical boundaries only): DECREASES if V1's rate interval lies entirely below V0's; INCREASES if entirely above; NO DETECTABLE DIFFERENCE if the intervals overlap and both datasets have 10 or more events; otherwise INCONCLUSIVE. Disjoint intervals are classified whatever the event count.
VALIDATION CRITERION for the conditional decisions (P-A8-7 and P-A8-9) - report only "met" or "not met", with the numbers; I will record the final status after review: MET if (1) all 8 V1 runs have 0 LATE cycles and 0 warnings, AND (2) the V1-vs-V0 primary classification is DECREASES, AND (3) the harness processes kept their placements and priorities in every V1 run, AND (4) every V1 run is valid. Otherwise NOT MET. Always report the zero-event upper bounds and the implied window and 10-window false-rollback bounds.
CALIBRATION CRITERION for P-A8-8 (thresholds are [ASSUMPTION]; report the numbers beside the verdict): the calibration is "stable under keep-hot" if the spread/median of the 30 calibrated counts is at most 0.10 AND at least 28 of the 30 per-repetition execution p50 values lie within 15% of 1000 us; otherwise "not stable". Print the earlier A8b C-idle and C-load spread/median (0.389 and 0.479) beside it.
Allowed statements: supported, contradicted or inconclusive, with numbers; causes stay [UNVERIFIED].

**Not part of the verbatim text; fixed before the first run (Claude Code):**
- Conventions are in `config/a8e.json` (harness, C-hot, analysis) and `config/wake-a8e.json` (W-K2/W-K3); both sha256 are logged with this section. Tools: `scripts/run-a8e.sh`, `scripts/run-wake.sh --study a8e`, `scripts/target/keephot.sh` with `scripts/lib/keephot.sh`, analysis `scripts/analyze-a8e.py` with `scripts/lib/a8e_logic.py`.
- Lateness = `ts_us − release_us` of every `lka_steer.csv` row in cycle order (`scripts/analyze-harness.py`); for W-K2/W-K3 `woke − target` of the wakeprobe rows. The WRAP RULE uses absolute block-minimum differences (a rise of more than 500 µs is a wrap too); a last block shorter than 100 wakes is a block. Exposure = included cycles; counts are strictly above the threshold; exact Poisson 95 % intervals compared strictly (touching = overlap); the rate ratio V1/V0 with the exact conditional-binomial interval, a 0 count reported as not estimable with its bound.
- LATE = `late` of `actuator_gw.csv`; warnings = `warn` (e2e > `warn_us` 3000 µs); e2e and rx_delay over FRESH rows (as in A8). The zero-event bounds are one-sided exact (Clopper–Pearson) 95 % upper bounds on the per-cycle probability, computed for warnings and for LATE (V1, and V0 beside it): p = 1 − 0.05^(1/n) for 0 events; window of 100 cycles 1 − (1 − p)^100; 10 windows 1 − (1 − window)^10.
- Run validity (harness): TIMING-READY before and after; run exit 0; target clean after (no harness, diag or spinhot process, no region); placement read back with `pidin` once per run about 25 s after the three harness processes appear (thread 1: `lka_steer` FIFO `lka_prio` runmask of `lka_cpu`, `actuator_gw` FIFO `gw_prio` on `gw_cpu`, `vehicle_plant` FIFO `plant_prio` on `plant_cpu`, all from `build/a8/a8.params`), the same in V0 and V1; each process's self-reported placement `-> OK`; all three complete, 6000 lka and gw rows, no drops; duration within 1 s; host idle snapshot pair present and below 95 °C; host `min_perf_pct` 10, no disabled cpuidle state, idle precheck rising; guest boot id `ae5cd1ceb712950323c4367a2e060e74`. V1 in addition: spinner readback (FIFO 1, runmask of its CPU) at start and during the run, and stop verified by `pidin`; V0 runs have no spinner. C-hot: the same host/target/timing rules, 30 repetitions with `calib_rc` 0 and 200 executions each, calprobe placement `-> OK`, spinner readbacks and stop. W-K2/W-K3: the A8d wake-run validity (`scripts/analyze-wake.py` `a8d_validity`) plus the boot id.
- VALIDATION part (3) = the `pidin` readback OK and every self-reported placement OK in every V1 run; part (4) counts every V1 run performed, including an invalid run and its rerun. CALIBRATION: spread/median = (max − min) / nearest-rank median of the 30 counts (as in A8b); "within 15 % of 1000 µs" = |p50 − 1000| ≤ 150 µs (inclusive); per-repetition p50 = nearest rank of its 200 executions.
- The floor line of this guest boot is EXPLORATORY: every segment floor of every valid A8e run (harness and W-K2/W-K3) at the guest time of its first included wake, unwrapped in time order (+1000 µs per drop > 500 µs), least-squares line. No classification is drawn from it.
- Tool tests before this section (not datasets; `results/raw/a8e/functional/`, never read by the analysis): `a8e-FT-*` (keep-hot + 20 s harness) and `a8e-CFT-*` (keep-hot + 3 calprobe repetitions). The first FT attempt exposed a host-wrapper bug (`ls -t … | head -1` under `pipefail` exits 141 once the listing exceeds one buffer); fixed in the host scripts before this section, no harness binary, source or target-side logic changed.

**Recorded before the runs** (`results/logs/a8e-progress.txt`, "PRE-REGISTERED" line, with this file's sha256 at that moment, the sha256 of the §15.1 text and those of `config/a8e.json` and `config/wake-a8e.json`).

### 15.2 Runs (A8e)

- **Order** (`results/logs/a8e-runs-sequence.txt`): V0a, V1, K2, K3, CHOT, V0b. Harness runs 12 (12 valid), wake runs 2 (2 valid), calibration runs 1 (1 valid); `results/qnx/a8e/summary.json` → `*_runs[].validity`.
- **Harness:** `scripts/run-harness.sh RA 60` unchanged (build/a8 binaries identical to a rebuild from the committed sources), 6000 cycles per run; keep-hot: `spinhot` FIFO 1 on guest CPUs 1, 2, 3 (V1, C-hot), none in V0a/V0b.

| run | condition | valid | guest t0 s | wraps | excluded wakes | segment floors µs | excess >250 | >500 | >1000 | excess p50/p99.9/max | LATE | warnings | e2e p50/p99/p99.9/max µs | rx_delay p50/p99/max µs | placement readback | keep-hot readback (start/mid/stop) | work_iters |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| a8e-V0a-20261203T192505 | V0a | valid | 1929.07 | 0 | 0 | 613 | 46 | 14 | 7 | 113/1165/2619 | 0 | 5 | 1641/1861/2854/4563 | 55/160/2405 | OK | -/-/- | 2711276 |
| a8e-V0a-20261203T192622 | V0a | valid | 2005.59 | 0 | 0 | 601 | 11 | 2 | 2 | 54/278/2801 | 1 | 2 | 1705/1847/2198/4170 | 21/134/2202 | OK | -/-/- | 2782098 |
| a8e-V0b-20261203T194347 | V0b | valid | 3051.09 | 0 | 0 | 392 | 20 | 7 | 7 | 62/1040/3252 | 0 | 3 | 1413/1574/2660/4687 | 22/144/2520 | OK | -/-/- | 2557447 |
| a8e-V0b-20261203T194504 | V0b | valid | 3127.86 | 0 | 0 | 376 | 10 | 1 | 0 | 60/286/610 | 0 | 0 | 1394/1535/1659/2228 | 22/143/2809 | OK | -/-/- | 2541579 |
| a8e-V1-20261203T192739 | V1 | valid | 2084.7 | 0 | 0 | 582 | 0 | 0 | 0 | 10/28/39 | 0 | 0 | 1556/1648/2003/2076 | 9/17/31 | OK | OK/OK/OK | 2522227 |
| a8e-V1-20261203T192858 | V1 | valid | 2164.55 | 0 | 0 | 565 | 0 | 0 | 0 | 10/28/75 | 0 | 0 | 1647/1752/2040/2119 | 8/16/27 | OK | OK/OK/OK | 2862266 |
| a8e-V1-20261203T193018 | V1 | valid | 2244.41 | 0 | 0 | 548 | 2 | 1 | 0 | 11/31/573 | 0 | 0 | 1516/1708/2092/2226 | 7/19/1751 | OK | OK/OK/OK | 2577735 |
| a8e-V1-20261203T193138 | V1 | valid | 2324.23 | 0 | 0 | 534 | 0 | 0 | 0 | 9/29/33 | 0 | 0 | 1579/1671/2002/2054 | 8/16/36 | OK | OK/OK/OK | 2719364 |
| a8e-V1-20261203T193258 | V1 | valid | 2404.16 | 0 | 0 | 518 | 0 | 0 | 0 | 9/26/32 | 0 | 0 | 1488/1576/1849/2010 | 8/17/64 | OK | OK/OK/OK | 2545823 |
| a8e-V1-20261203T193418 | V1 | valid | 2483.99 | 0 | 0 | 503 | 0 | 0 | 0 | 8/24/34 | 0 | 0 | 1528/1636/2017/2129 | 8/16/97 | OK | OK/OK/OK | 2630086 |
| a8e-V1-20261203T193538 | V1 | valid | 2563.82 | 0 | 0 | 487 | 0 | 0 | 0 | 8/28/29 | 0 | 0 | 1471/1587/1984/2055 | 8/17/49 | OK | OK/OK/OK | 2569347 |
| a8e-V1-20261203T193657 | V1 | valid | 2643.69 | 0 | 0 | 471 | 0 | 0 | 0 | 9/27/37 | 0 | 0 | 1439/1531/1814/1983 | 9/19/35 | OK | OK/OK/OK | 2441375 |

### 15.3 Results as pre-registered (numbers from `results/qnx/a8e/summary.json`, generated by `scripts/analyze-a8e.py`)

| dataset | runs | cycles | included | wraps | excluded | excess >250 | >500 | >1000 | rate >500 per 100k [95 %] | rate >250 | rate >1000 | LATE | warnings | max warnings per 100 cycles |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| V0a | 2 | 12000 | 12000 | 0 | 0 | 57 | 16 | 9 | 133.33 [76.21, 216.52] | 475.00 [359.76, 615.42] | 75.00 [34.29, 142.37] | 1 | 7 | 1 |
| V1 | 8 | 48000 | 48000 | 0 | 0 | 2 | 1 | 0 | 2.08 [0.05, 11.61] | 4.17 [0.50, 15.05] | 0.00 [0.00, 7.69] | 0 | 0 | 0 |
| V0b | 2 | 12000 | 12000 | 0 | 0 | 30 | 8 | 7 | 66.67 [28.78, 131.36] | 250.00 [168.67, 356.89] | 58.33 [23.45, 120.19] | 0 | 3 | 1 |
| V0 | 4 | 24000 | 24000 | 0 | 0 | 87 | 24 | 16 | 100.00 [64.07, 148.79] | 362.50 [290.35, 447.14] | 66.67 [38.11, 108.26] | 1 | 10 | 1 |

**Session stability (V0a vs V0b, primary):** V0a 133.33 [76.21, 216.52], V0b 66.67 [28.78, 131.36] per 100k; intervals overlap: STABLE.

**Classification V1 vs V0:**

| threshold | V1 rate [95 %] | V0 rate [95 %] | rate ratio V1/V0 [95 %] | classification |
|---|---|---|---|---|
| excess > 1000 µs (secondary) | 0.00 [0.00, 7.69] | 66.67 [38.11, 108.26] | not estimable (k1 = 0); the data allow only the upper bound (upper 0.1296) | DECREASES |
| excess > 250 µs (secondary) | 4.17 [0.50, 15.05] | 362.50 [290.35, 447.14] | 0.011 [0.001, 0.043] | DECREASES |
| excess > 500 µs (PRIMARY) | 2.08 [0.05, 11.61] | 100.00 [64.07, 148.79] | 0.021 [0.001, 0.128] | DECREASES |

**VALIDATION CRITERION (P-A8-7, P-A8-9): met.**

- (1) all 8 V1 runs have 0 LATE cycles and 0 warnings: met (LATE per run 0, 0, 0, 0, 0, 0, 0, 0; warnings per run 0, 0, 0, 0, 0, 0, 0, 0)
- (2) the V1-vs-V0 primary classification is DECREASES: met (DECREASES)
- (3) the harness processes kept their placements and priorities in every V1 run: met (pidin readback OK, OK, OK, OK, OK, OK, OK, OK)
- (4) every V1 run is valid: met (8 of 8 valid)

**Upper bounds** (one-sided exact 95 %, per cycle; window = 100 cycles; 10 windows):

| dataset, event | observed | cycles | upper bound per cycle | window bound | 10-window (false rollback) bound |
|---|---|---|---|---|---|
| V0, late | 1 | 24000 | 1.976e-04 | 0.0196 | 0.1794 |
| V0, warn | 10 | 24000 | 7.067e-04 | 0.0682 | 0.5068 |
| V1, late | 0 | 48000 | 6.241e-05 | 0.0062 | 0.0605 |
| V1, warn | 0 | 48000 | 6.241e-05 | 0.0062 | 0.0605 |

### 15.4 Calibration under keep-hot (C-hot)

Run `a8e-CHOT-20261203T194229`: valid; placement `uid=0 cpu=1 prio=60 runmask_set=0(EOK) run=0x2 inherit=0x2 setsched=0(EOK) policy=FIFO prio=60 -> OK`.

| rep | work_iters | round medians µs | exec p50 µs | exec max µs |
|---|---|---|---|---|
| 0 | 2562005 | 727, 1060, 1013 | 919 | 1306 |
| 1 | 2560464 | 778, 1005, 999 | 976 | 1303 |
| 2 | 2516081 | 787, 1007, 1003 | 1225 | 1292 |
| 3 | 2560153 | 806, 987, 982 | 1258 | 1310 |
| 4 | 2568829 | 796, 994, 984 | 1228 | 1317 |
| 5 | 2516899 | 781, 969, 1050 | 927 | 1286 |
| 6 | 2567866 | 630, 1240, 997 | 986 | 1322 |
| 7 | 2561251 | 781, 1013, 987 | 1279 | 1324 |
| 8 | 2563744 | 796, 982, 998 | 1094 | 1467 |
| 9 | 2554356 | 791, 982, 1008 | 1188 | 1345 |
| 10 | 2654656 | 664, 1177, 964 | 1051 | 1368 |
| 11 | 2561538 | 711, 1116, 984 | 1229 | 1326 |
| 12 | 2557181 | 794, 998, 987 | 1255 | 1313 |
| 13 | 2520122 | 802, 973, 1017 | 1239 | 1294 |
| 14 | 2546892 | 798, 996, 988 | 1251 | 1311 |
| 15 | 2510231 | 796, 1009, 992 | 1252 | 1292 |
| 16 | 2526971 | 769, 1016, 1013 | 1215 | 1310 |
| 17 | 2507954 | 797, 980, 1021 | 1244 | 1294 |
| 18 | 2554700 | 780, 1020, 984 | 1252 | 1525 |
| 19 | 2938708 | 802, 996, 852 | 1411 | 1565 |
| 20 | 2654167 | 796, 982, 964 | 1237 | 1506 |
| 21 | 2550645 | 759, 1030, 1003 | 1054 | 1495 |
| 22 | 2800602 | 787, 1015, 894 | 1244 | 1419 |
| 23 | 2594682 | 739, 1060, 984 | 1041 | 1336 |
| 24 | 2563076 | 778, 1007, 996 | 1238 | 1306 |
| 25 | 2496908 | 783, 999, 1024 | 1184 | 1445 |
| 26 | 2484016 | 780, 1012, 1020 | 983 | 1291 |
| 27 | 2525470 | 782, 988, 1025 | 1238 | 1463 |
| 28 | 2533665 | 805, 968, 1013 | 1262 | 1311 |
| 29 | 2592984 | 781, 1015, 973 | 1287 | 1338 |

**CALIBRATION CRITERION (P-A8-8; thresholds [ASSUMPTION]): not stable.** Spread/median of the 30 counts 0.1778 (limit 0.1; counts 2484016–2938708, median 2557181); execution p50 within 15 % of 1000 µs: 9 of 30 (need 28). A8b without keep-hot: C-idle 0.389, C-load 0.479.

### 15.5 W-K2 and W-K3 (EXPLORATORY, never pooled)

| run | guest CPU | valid | wakes | wraps | excluded | segment floors µs | excess >250 | >500 | >1000 | excess p50/p99.9/max | rate >500 per 100k [95 %] |
|---|---|---|---|---|---|---|---|---|---|---|---|
| a8e-WK2-20261203T193817 | 2 | valid | 12000 | 0 | 0 | 441 | 0 | 0 | 0 | 14/38/55 | 0.00 [0.00, 30.74] |
| a8e-WK3-20261203T194023 | 3 | valid | 12000 | 0 | 0 | 416 | 1 | 0 | 0 | 14/43/256 | 0.00 [0.00, 30.74] |

### 15.6 Wraps, floor line of the new guest boot, host view

- **Wraps found:** 0 in 14 runs.
- **Floor line (EXPLORATORY, boot `ae5cd1ceb712950323c4367a2e060e74`):** floor = 1004.691 + -0.202884 × t µs (14 segment floors, max \|residual\| 11.683 µs, -4928.9 s per 1000 µs).

| run | condition | deep-state entries CPUs 0-7 | deep time fraction CPUs 0,2,4,6 | `scaling_cur_freq` CPUs 0,2,4,6 at snapshots kHz | max temp °C start/end |
|---|---|---|---|---|---|
| a8e-V0a-20261203T192505 | V0a | 367014 | 0.9025 | 400173–4312171 | 71/71 |
| a8e-V0a-20261203T192622 | V0a | 619370 | 0.8324 | 507889–4100041 | 71/75 |
| a8e-V0b-20261203T194347 | V0b | 573268 | 0.8404 | 400000–4363318 | 85/80 |
| a8e-V0b-20261203T194504 | V0b | 639061 | 0.8427 | 400000–4171036 | 80/80 |
| a8e-V1-20261203T192739 | V1 | 295127 | 0.2253 | 460576–4275273 | 74/90 |
| a8e-V1-20261203T192858 | V1 | 313728 | 0.2118 | 400000–4220255 | 81/86 |
| a8e-V1-20261203T193018 | V1 | 241657 | 0.2243 | 400000–4357344 | 89/90 |
| a8e-V1-20261203T193138 | V1 | 306514 | 0.2278 | 448602–4304143 | 80/93 |
| a8e-V1-20261203T193258 | V1 | 355165 | 0.2280 | 755868–4323114 | 89/94 |
| a8e-V1-20261203T193418 | V1 | 412207 | 0.2174 | 848101–4152154 | 91/94 |
| a8e-V1-20261203T193538 | V1 | 384011 | 0.2312 | 846935–4400044 | 92/91 |
| a8e-V1-20261203T193657 | V1 | 376319 | 0.2239 | 396521–4100041 | 93/92 |
| a8e-WK2-20261203T193817 | W-K2 | 603723 | 0.6549 | 985075–4400044 | 89/89 |
| a8e-WK3-20261203T194023 | W-K3 | 676479 | 0.6524 | 400000–4350914 | 86/88 |
| a8e-CHOT-20261203T194229 | C-hot | 275637 | 0.2343 | 737175–4100000 | 85/90 |

Max zone temperature over all runs: 71–94 °C (stop limit 95 °C [ASSUMPTION]).

### 15.7 Interpretation (three levels kept apart)

**OBSERVED (E-Q unless marked):**
- Session: V0a and V0b agree (STABLE); V1 vs V0 on the primary metric: 2.08 [0.05, 11.61] vs 100.00 [64.07, 148.79] per 100k, ratio 0.021 [0.001, 0.128], **DECREASES**; secondary > 250 µs DECREASES, > 1000 µs DECREASES.
- VALIDATION CRITERION **met**: V1 48000 cycles with 0 LATE and 0 warnings (V0: 24000 cycles, 1 LATE, 10 warnings, at most 1 per 100 cycles); one-sided 95 % upper bound per cycle for V1 warnings 6.241e-05, i.e. at most 0.0062 for a 100-cycle window and 0.0605 for at least one of 10 windows.
- lka wake lateness max per run: V1 508–1121 µs, V0 986–3644 µs; e2e max per run V1 1983–2226 µs, V0 2228–4687 µs (warn_us 3000); e2e p50 per run V1 1439–1647, V0 1394–1705 µs; run floors V1 471–582, V0 376–613 µs; wraps found in all runs: 0.
- W-K2/W-K3 (exploratory): guest CPU 2: 0 events > 500 µs of 12000, excess max 55 µs; guest CPU 3: 0 events > 500 µs of 12000, excess max 256 µs.
- C-hot: CALIBRATION CRITERION **not stable**: spread/median 0.1778 (A8b C-idle 0.389, C-load 0.479); per-repetition execution p50 919–1411 µs, 9 of 30 within 15 % of 1000 µs. The harness's own calibrated `work_iters` per run: V1 2441375–2862266, V0 2541579–2782098.
- Host (E-H): deep time fraction of CPUs 0,2,4,6 per run V1 0.212–0.231, V0 0.832–0.903; max zone temperature V1 74–94 °C, V0 71–85 °C, C-hot 85–90 °C (limit 95 °C).
- Floor line of this boot (exploratory): slope -0.202884 µs/s, max \|residual\| 11.683 µs.

**SUPPORTED INFERENCE:**
- With keep-hot spinners on guest CPUs 1, 2 and 3 the unchanged harness ran 8 runs without a deadline miss or a warning, and the above-floor tail of the `lka_steer` wake dropped by the ratio above; this matches the A8d probe result (K0) and the pre-registered validation is met. The harness kept its placements and priorities beside the FIFO 1 spinners.
- Keep-hot does not make the synthetic work calibration stable by the pre-registered thresholds: the counts vary less than in A8b, but the execution of a calibrated count still mostly misses 1000 µs by more than 15 %.

**[UNVERIFIED]:** why execution of a calibrated count runs above 1000 µs under keep-hot (host frequency or thermal limits at 74–94 °C are candidates, not measured); why the floor slope of this boot differs in sign and size from the earlier boot; whether keep-hot holds under candidate load (A12 C1–C3) and with the supervisor running.

### 15.8 Confounders

1. **Heat:** the spinners keep three host cores busy; the host reached 74–94 °C during V1 against 71–85 °C in V0. Frequency was read only at the start/end snapshots.
2. **Order:** the 8 V1 runs ran back to back between V0a and V0b; the floor moved 471–582 µs during V1.
3. **Small V0:** 2 + 2 runs in V0a + V0b; V0 holds 24 primary events.
4. **Readback load:** one `pidin` readback over ssh per harness run (V0 and V1 alike) and, in V1, one spinner readback.
5. **Work size:** the harness calibrates its own `work_iters` per run (see above), so e2e mixes the platform with the work size (P-A8-8).
6. **One boot, one host state:** all runs on boot `ae5cd1ceb712950323c4367a2e060e74`; the first-boot A8c/A8d floor line does not apply.


### 15.9 Correction (A8f, user decision 2026-12-03, Prompt 15)

The A8c ratio A1s/A1n at > 1000 µs (0.216 [0.087, 0.472], `results/qnx/a8c/summary.json` → `classification.comparisons."1000"."A1s vs A1n"`) is **withdrawn as a causal claim**: it must not be read as the host sampler cutting the wake tail by the inverse of that ratio. (A8c classified it INCONCLUSIVE, underpowered; this note withdraws the reading, not a classification.)
- OBSERVED (E-Q, A8c raw, recorded in the A8e decision record): the paired A1s/A1n run floors differed by only 13–16 µs (A1s 525, 556, 587, A1n 512, 543, 571 µs); events > 1000 µs per run A1s 6, 0, 2, A1n 30, 4, 3: one A1n run held 30 of the 37 A1n events.
- SUPPORTED INFERENCE: the difference comes from between-run clustering (overdispersion), not from the sampler; pooled exact Poisson intervals, which assume independent events, may therefore be optimistic. Run-level intervals: `results/qnx/a8f/runlevel.md` (A8f Task 4).

### 15.10 Correction (A9r, user decision 2026-12-03, Prompt 16): e2e maxima were fresh-only

The e2e statistics in §15.2–15.8 (and in the A8/A8b summaries) were computed over FRESH cycles only, so a LATE cycle whose command arrived after the deadline was left out of the maximum. From A9r on, e2e is reported over ALL cycles that have an e2e value (late included), with fresh-only as a secondary line and "no e2e" counted (P-A8-1 A9 review decision; `scripts/lib/e2e_stats.py`). Recomputed from raw (`scripts/analyze-e2e.py` → `results/qnx/a8f/e2e-all.md`):

- OBSERVED: A8e V0a `a8e-V0a-20261203T192622` p99.9: fresh-only 2198 µs, all cycles 2205 µs.
- OBSERVED: A8e V0a `a8e-V0a-20261203T192622` max: fresh-only 4170 µs, all cycles 5090 µs.
- OBSERVED: A8e V0a `(pooled)` p99.9: fresh-only 2622 µs, all cycles 2794 µs.
- OBSERVED: A8e V0a `(pooled)` max: fresh-only 4563 µs, all cycles 5090 µs.
- Every other group (A8 RA, A8 RB, A8 RC, A8 RD, A8b H-3n, A8b H-3s, A8e V0b, A8e V1) is unchanged: no late cycle there has an e2e value.
- Statements that change (`results/qnx/a8f/e2e-changed-statements.jsonl`, 5): VEHICLE_HARNESS §15.2-15.8; VEHICLE_HARNESS §15.2-15.8; PLATFORM_FACTS A8e rows; PLAN_CHANGE_PROPOSALS A8e evidence; PLAN_CHANGE_PROPOSALS A8e evidence. The texts above are kept as written (history); this note supersedes their e2e maxima. No earlier classification is changed here.

## 16. Thermal throttle rule (A8f; P-A8-9 A8f decision)

- From A8f on, every host idle snapshot (`scripts/host-idle-snapshot.py`, taken at the start and the end of each run by `scripts/run-a8e.sh` and `scripts/run-wake.sh --study a8d|a8e`) also records, per snapshot CPU, the read-only counters `/sys/devices/system/cpu/cpuN/thermal_throttle/core_throttle_count` and `package_throttle_count`, and the package temperature (`package_temp_mC`, thermal zone type `x86_pkg_temp`).
- **Rule:** a timing run is **INVALID** if any of these counters increased between its start and end snapshots (`throttle_increased()`; CLI `scripts/host-idle-snapshot.py --throttle-check FILE`, exit 1). CPUs whose counters cannot be read are reported as unreadable, never as "no increase". Operating condition: the laptop runs on AC power, on a hard surface, with the vents clear.
- Scope: the rule applies to runs taken after A8f. A8d and A8e snapshots have no counters, so throttling during those runs cannot be checked afterwards [UNVERIFIED]; their analyses are not changed. The analysis of the next timing step (A12) adds the check to its run validity.
- Sanity check (no load, no run): `results/logs/a8f-throttle-sanity.txt`.
- **Host turbo OFF (P-A12-2, PROMPT 21):** every timing run from A12 on requires `intel_pstate/no_turbo` = 1 (`scripts/host-turbo.py check`; enforced by `scripts/run-conditions.sh` per block and per trial, and by `scripts/lib/thermal-gate.sh`). This is a controlled host operating-point change intended to address the A12 package throttling; it is not a proven root-cause fix and does not fix the clock. The throttle rule above is unchanged and alone decides validity of this kind. Host CPU frequency samples before and after each trial are diagnostic only. Results are tagged "host turbo OFF"; earlier absolute numbers and the plan §10.3 reference values are historical.
- **INVALID-trial policy (PROMPT 21):** an INVALID trial is kept as evidence and its slot repeated at most once; a block stops at 3 INVALID trials or a slot invalid twice (`scripts/lib/trial_policy.py`).

## 17. Telemetry record rings and `mirror_ctl` (A10; P-A10-1 ACCEPTED)

- **What changed in the harness (additive):** `lka_steer`, `actuator_gw` and `vehicle_plant` (and the new `mirror_ctl`) each create one POSIX shared-memory ring at startup (`/ballast_tele_lka`, `/ballast_tele_gw`, `/ballast_tele_plant`, `/ballast_tele_mirror`; `vehicle/common/bv_tring.{h,c}`, adapter `bv_tring_qnx.c`: `shm_open` `O_CREAT|O_EXCL`, so a stale object is refused; the object is pre-touched before the header is written). A creation failure is loud (exit 7). The CSV and meta written at run end are unchanged in format; the meta gains one line `tele_ring=0|1`.
- **Ring:** 128-byte slots (a sequence word + 15 payload words), power-of-two capacity (default 4096), single writer, overwrite-oldest, never blocks, no system call or allocation on publish. Writer: slot seq = 2i+1, release fence, payload stores, seq = 2i+2 (release), head = i+1 (release). Reader (`bv_tring_read`, private cursor): head (acquire); if lapped, resync to head − capacity + 1 and count drops; a slot whose seq ≠ 2i+2 is skipped and counted (torn if odd); copy; acquire fence; recheck the seq.
- **Placement of each publish (off the measured path by construction):** `lka_steer`: after `finished`, the command push and pulse, and the row store. `actuator_gw`: after the decisions, the row store, the actuator-section write, the timer re-arm and the handler-time measurement (`handler_cycles` excludes the publish). `vehicle_plant`: after the state write and the row store (it uses the loop's own `now`, no extra clock read), and, since A11 (A10 review decision), **after** the loop's skip decision (`after = bvq_now_us()`, then `skipped_wakes` for each boundary already passed) and before the end-of-run check, so publication cannot influence the plant's own skip accounting. (In the A10 binaries the publish came before the skip check; A10's plant `rows`/`skipped_wakes` were reported without interpretation.) A12's publication-on/off comparison still covers the whole harness. `mirror_ctl`: after the completion stamp and the row store.
- **Switch:** `--no-tele-ring` on every producer (default ON). `scripts/target/a8-run.sh` refuses stale ring objects at start and removes them at the end and in `--clean`.
- **Reader:** `ballast-telemetry` (`vehicle/telemetry/`) opens each ring `O_RDONLY` and maps it `PROT_READ`; it never writes shared state.
- **Stream contract (receiver check `scripts/lib/telerecv.py`, used by `scripts/telemetry-recv.py`):** one JSON object per line with `src, kind, boot_id, ts_monotonic_us, txid, candidate_version, placement_cpu, run_id, index`, plus the fields of its kind: `function_cycle` (fn, cycle, release_us, compute_us, cmd_seq), `gateway_verdict` (fn, cycle, e2e_us, fresh, late, warn), `actuator` (cmd_seq, fresh, applied_delta, fn_state), `plant` (plant_ts_us, plant_age_ms, plant_lag, e_y, e_psi, s, delta_applied, tlc_ms), `vehicle_mode`, `drops` (sources, reconnects, queue_drops_total). Per `src`: `ts_monotonic_us` non-decreasing and `index` increasing (gaps counted); `boot_id` constant.
- **`vehicle_mode` record (A12 Task 2; P-A11-1 option (b), ACCEPTED):** `ballast-telemetry` also maps the harness region `/ballast_a8_vehicle` `O_RDONLY`/`PROT_READ` and reads the plant section (section 3) once per poll with seqlock loads only (`tl_mode_read`, header checked with `bv_region_validate`). It emits one record with `src "mode"`, `kind "vehicle_mode"`, fields `mode` (`PARKED` or `DRIVE`; anything else is a `bad_mode` contract violation), `mode_seq`, `plant_ts_us` (= `ts_monotonic_us`, the plant's publication time) and `observed_us` (when telemetry read it), on the first consistent read and then whenever `mode_seq` differs from the last emitted one (`tl_modew_step`): at most one per poll, none while the mode is unchanged, none on a mid-write (UNAVAILABLE), never-written (INVALID) or absent/not-READY region (each counted). `index` counts the mode records; `run_id` is the plant ring's run id once attached (else `none`). A `mode_seq` changed twice between two polls is reported once, with the newest value (the gap is visible in `mode_seq`). The plant record (§4A.6) and every producer are unchanged. End-of-run line: `ballast_telemetry: src=mode maps= emitted= unchanged= unavailable= invalid= absent= queue_drops= last_mode_seq=`. Smoke on the target: `scripts/a12-vmode.sh run` (functional only, no timing claim).
- **`mirror_ctl`** (`vehicle/mirror_ctl/`, logic `mc_logic.{h,c}`): comfort function on CPU 3, FIFO 50, period 50 ms, deadline 40 ms, warn 30 ms (profile `functions.mirror_ctl` in `config/functions.json`); work = a one-axis mirror model (30 deg/s, ±30 deg; compiled constants equal to `config/functions.json` `mirror_ctl.rate_deg_s`/`limit_deg`, which `mirror_ctl` does not read) sub-stepped to about `--work-us`, self-calibrated at start like `lka_steer` (3 rounds × 10 periods, median). It writes per-cycle rows and its ring. **Since A11** it also publishes the timing + heartbeat status of plan §5.1/§483 (the F-05b evidence source) in region section 6 with the same `bv_sec` seqlock `lka_steer` uses for section 1 (`vehicle/common/bv_status.{h,c}`, tests `tests/vehicle/test_status.c`): heartbeat +1 per cycle, last release/completion/response, cumulative late/warn and a state (STARTING/RUNNING/DONE), written AFTER the completion stamp, the row store and the ring publish; alive 1 while running, DONE and alive 0 at the orderly end. It attaches the region with `--params a8.params` (bounded attach, exit 4 on failure); `--status off` runs it without the region (standalone). Staleness for a reader: age of the last completion stamp ≥ `max_age_ms` (150 ms in the profile) ⇒ stale (boundary inclusive, plan §5.3). `vstatus` (`vehicle/vstatus/`) is a read-only reader (O_RDONLY, PROT_READ). Layout check: `results/logs/a11-layout-check.txt` (every v1 offset unchanged; `lka_steer`, `actuator_gw`, `vmode` and `bv_shm.c` unchanged). No supervisor-side logic exists yet (step D/E).
- **Validity:** A8/A8e results were measured with the pre-ring binaries and are not re-labelled. A12 starts with a rebuilt-harness validation and a publication-on/off comparison before any baseline (P-A10-1 obligation). A10 runs are functional only (`results/qnx/a10/summary.md`).
