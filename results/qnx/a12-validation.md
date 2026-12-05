# A12 Task 3: rebuilt-harness validation, telemetry on/off decision, thermal idle check

PROMPT 20 (Rev 2), Step A12 Task 3. Evidence class: **E-Q** (QNX 8.0.5 in QEMU/KVM, emulated system) for the
trials; **E-H** for the host thermal counters and temperatures. PILOT/validation only: no latency claim is made here.

## Outcome

| Part | Result |
|---|---|
| (a) C0 validation run (200 warm-up + 6000 measured cycles, 63 s) | **NOT PASSED.** Two attempts, both **INVALID** by the unchanged A8f rule (a host `thermal_throttle` counter increased during the trial). The second attempt ran after the user-approved pre-trial cool-down gate passed. Per the user's instruction, timing then STOPPED: no retry loop, rule unchanged. |
| (b) 3 ON / 3 OFF interleaved, D-4 | **NOT RUN** (blocked by (a)). **D-4 is not decided.** `config/a13.json` keeps `"telemetry": "on"` only as the existing default, not as a D-4 result. |
| (c) thermal idle check (63 s, no guest workload started by us) | **PASSED:** no counter increased (`results/logs/a12-idle-20261206T001839.txt`). |

Consequence: the host cannot run the plan §10.2 timing workload (keep-hot spinners on guest CPUs 1-3, harness,
mirror_ctl and telemetry) for 63 s without package throttling. Every timing step that follows (the D-6 warn_us freeze,
the rc3 ladder, pilot block 1 and blocks 2-3) depends on valid trials and has **not** been run. This is reported as a
serious issue (PROMPT 20 serious-issue rule).

## What was run

1. Trial 1 (`scripts/run-conditions.sh --seed 1 --block 0 --trials-per-condition 1 --conditions C0 --tag a12val`):
   TIMING-READY + performance profile before the block (`results/logs/pin-20261206-001655-verify-69522.txt`), log
   `results/logs/a12val-b0-s1-20261206T001655.txt`. Functionally complete (the receiver got every record with 0 contract
   violations); INVALID by the throttle rule.
2. User decision (2026-12-06): a permanent pre-trial cool-down gate (`scripts/thermal-gate.py`, `scripts/lib/thermal-gate.sh`;
   T_gate 70 °C **[ASSUMPTION]**: no earlier VALID trial with throttle counters exists to derive it from, see
   `config/a13.json` `thermal_gate._evidence`; poll 10 s; bound 600 s; a bound overrun aborts the block). The gate is
   wired into `scripts/run-conditions.sh`, `scripts/run-a8e.sh`, `scripts/run-wake.sh` and `scripts/a7-wlat.sh`, and is
   recorded per trial (gate result, package temperature before/after, and an in-trial peak sampled every 5 s).
3. Trial 2 (same command after the gate was added): TIMING-READY + performance (`results/logs/pin-20261206-003318-verify-82033.txt`),
   log `results/logs/a12val-b0-s1-20261206T003318.txt`. The gate passed; the trial was INVALID again. STOP.
4. Idle check: `scripts/run-conditions.sh --thermal-idle` → `results/logs/a12-idle-20261206T001839.txt`.

No earlier VALID trial with throttle records exists, so there are no end temperatures to compare against (the user asked
for that comparison; it cannot be given).

## Evidence (verbatim tool output; raw trial dirs under the ignored `results/raw/`)

```
$ python3 scripts/host-idle-snapshot.py --throttle-check results/raw/a12val-b0-s1-20261206T001655/t01-C0-on/idle.jsonl --cpus 0-7
throttle_increased True between 'start' and 'end'; per cpu {'0': {'core_throttle_count': 0, 'package_throttle_count': 125}, '1': {'core_throttle_count': 0, 'package_throttle_count': 125}, '2': {'core_throttle_count': 123, 'package_throttle_count': 125}, '3': {'core_throttle_count': 123, 'package_throttle_count': 125}, '4': {'core_throttle_count': 2, 'package_throttle_count': 125}, '5': {'core_throttle_count': 2, 'package_throttle_count': 125}, '6': {'core_throttle_count': 0, 'package_throttle_count': 125}, '7': {'core_throttle_count': 0, 'package_throttle_count': 125}}; unreadable []
exit=1
$ python3 -c '<package_temp_mC of the start/end snapshots>' results/raw/a12val-b0-s1-20261206T001655/t01-C0-on/idle.jsonl
start 2026-12-06T00:16:58 package_temp_mC 72000
end 2026-12-06T00:18:16 package_temp_mC 84000
$ python3 scripts/host-idle-snapshot.py --throttle-check results/raw/a12val-b0-s1-20261206T003318/t01-C0-on/idle.jsonl --cpus 0-7
throttle_increased True between 'start' and 'end'; per cpu {'0': {'core_throttle_count': 0, 'package_throttle_count': 138}, '1': {'core_throttle_count': 0, 'package_throttle_count': 138}, '2': {'core_throttle_count': 0, 'package_throttle_count': 138}, '3': {'core_throttle_count': 0, 'package_throttle_count': 138}, '4': {'core_throttle_count': 0, 'package_throttle_count': 138}, '5': {'core_throttle_count': 0, 'package_throttle_count': 138}, '6': {'core_throttle_count': 138, 'package_throttle_count': 138}, '7': {'core_throttle_count': 138, 'package_throttle_count': 138}}; unreadable []
exit=1
$ python3 -c '<package_temp_mC of the start/end snapshots>' results/raw/a12val-b0-s1-20261206T003318/t01-C0-on/idle.jsonl
start 2026-12-06T00:33:31 package_temp_mC 68000
end 2026-12-06T00:34:49 package_temp_mC 83000
$ cat results/raw/a12val-b0-s1-20261206T003318/t01-C0-on/gate.jsonl
{"result": "pass", "t_gate_c": 70.0, "poll_s": 10.0, "bound_s": 600.0, "waited_s": 10.0, "temp_first_c": 72.0, "temp_pass_c": 52.0, "lowest_c": 52.0, "samples": 2}
$ python3 scripts/thermal-gate.py peak results/raw/a12val-b0-s1-20261206T003318/t01-C0-on/pkg-temp.txt
peak_c=86.0 samples=15
$ cat results/raw/a12val-b0-s1-20261206T003318/t01-C0-on/pkg-temp.txt | awk '{print $2}' | tr '\n' ' '
75.0 76.0 78.0 79.0 80.0 82.0 81.0 82.0 83.0 84.0 81.0 85.0 85.0 85.0 86.0 
$ grep -E 'throttle-check exit|package temperature' results/logs/a12-idle-20261206T001839.txt
snapshot 'start': cpus 0-7, max temperature 76.0 C, errors 0
snapshot 'end': cpus 0-7, max temperature 75.0 C, errors 0
throttle-check exit=0 (no thermal_throttle counter increased)
$ tail -1 results/raw/a12val-b0-s1-20261206T001655/t01-C0-on/recv-stdout.txt
{"boot_ids": ["edf72adc9c30e29cfd81207f5d048d16"], "connections": 1, "listen": "172.31.1.1:18300", "records": 90404, "violations_total": 0}
$ tail -1 results/raw/a12val-b0-s1-20261206T003318/t01-C0-on/recv-stdout.txt
{"boot_ids": ["edf72adc9c30e29cfd81207f5d048d16"], "connections": 1, "listen": "172.31.1.1:18300", "records": 90405, "violations_total": 0}
```

Reading: in trial 1, `package_throttle_count` rose on all host CPUs and `core_throttle_count` rose mainly on CPUs 2 and 3.
In trial 2, the package counter rose on all CPUs and the core counter on CPUs 6 and 7. The in-trial package temperature
climbed steadily from the first sample to the peak. A 10 s cool-down below T_gate therefore does not prevent throttling:
the sustained load reaches the throttle point within about one trial. This is an E-H observation about this laptop host,
not about QNX.

## Other Task 3 changes

- `run.max_duration_s` raised from 60 to 63 s (`config/functions.json`, `docs/VEHICLE_HARNESS.md` rows; derived caps
  7560/7800/84240) so that one run holds 200 + 6000 cycles plus margin. Deviation: the plan table value was 60 s
  **[ASSUMPTION]** before; the change is in the harness configuration, not in the plan.
- The tools used by this task land in this commit: `scripts/run-conditions.sh` + `scripts/target/cond-trial.sh` +
  `config/a13.json` (the TASK 6 runner, used here for the C0 validation run), and the thermal gate with its tests
  (`tests/scripts/test_thermal_gate.py`, `results/logs/a12-thermal-gate-tests.txt`).

## Open

- **[VERIFY] / decision for the user:** how to get valid timing trials on this host (a different host, a shorter trial,
  or fewer keep-hot spinners: each would change the protocol or its parameters and needs a plan-change proposal).
  The throttle rule and T_gate were not changed.
- D-4 (telemetry on/off) is open until (b) can run.
