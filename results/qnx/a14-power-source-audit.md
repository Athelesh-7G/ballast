# A14 host power-source audit (PROMPT 24, user decision 2026-12-06)

Host-side audit, read-only, no sudo. Raw evidence:
`results/logs/a14-power-journal-20261206.txt` (the exact `journalctl` commands and every matching line, boots -3 … 0).

## What the logs can show

- The kernel logs the AC adapter state **once, at boot** (`ACPI: AC: AC Adapter [ADP1] (on-line|off-line)`). Neither the
  system journal nor the user journal holds an AC on/off **transition** record in any of the four boots (no line matches
  `on-line`, `off-line`, `on battery`, `discharg`, `power source`, `line power` after boot). The only later power line is
  `tracker-miner-f: Running on LOW Battery, pausing`, which shows the battery was in use and low at that moment.
- So a block can be **shown on battery** at a moment that has a LOW-battery line or a direct sysfs reading, but a block can
  **not** be shown on AC from the logs unless AC was on-line at boot **and** nothing later is known; even then a later
  unplug would leave no log line. Every "on AC" statement below is therefore at best UNVERIFIED.

## Boots and blocks (OBSERVED lines; block times from the block ids, host local time +05:30)

| host boot | AC at boot (kernel) | later power lines | timing blocks in this boot | power source during the blocks |
|---|---|---|---|---|
| 0 (2026-12-06 15:31:36 →) | **off-line** 15:31:36 | LOW Battery 16:29:00; sysfs ADP1 online=0, BAT1 Discharging, capacity 19, read after the stopped block's last trial (16:30:49; `results/logs/a14-progress.txt`, "E3 planned series STOPPED"); sysfs online=1 at the A14-3 check, before the A14-3 smoke trial `smokek-b1-s2-20261206T163638` | P0 rerun `a14p0-b1-s241206-20261206T155126` (block start 15:51:26, last trial.json 16:17:58); smoke trials `smokek-b1-s1-*` (16:19:38 → 16:24:52; smoke, not result data); stopped planned containment block `a15k-b1-s241207-20261206T162519` (16:25:19 → last trial.json 16:30:49) | **P0 rerun: UNVERIFIED, likely battery** (AC off-line at boot, no on-line record, LOW battery 11 min after the block). **Stopped containment block: battery** (sysfs online=0 at its stop). Everything from the A14-3 commit on is checked per trial (`scripts/host-power.py`). |
| -1 (2026-12-06 04:07:55 → 13:09:10) | on-line 04:07:55 | none | A13 pilot blocks `a13-b1-…T055625`, `a13-b2-…T063009`, `a13-b3-…T082300` (and the other A13 blocks of 04:28 → 08:23); the first P0 block `a14p0-b1-s241206-20261206T125541` (boot A, block start 12:55:41, last trial.json 13:08:59) | **UNVERIFIED** (on-line at boot; no later record either way) |
| -2 (2026-12-05 22:20:41 → 2026-12-06 00:46:46) | **off-line** 22:20:41 | LOW Battery 23:46:10 | A12 validation `a12val-b0-s1-20261206T001655`, `a12val-b0-s1-20261206T003318`, idle check `a12-idle-20261206T001839` (not asked; listed for completeness) | **likely battery** (off-line at boot, LOW battery 30 min earlier, no on-line record) |

## Consequences (per the user decision)

- **P0:** the P0 rerun cannot be shown to have run on AC, so the 18 P0 trials are run **once more on AC** on the current
  boot after the containment blocks. The earlier P0 dataset (`results/qnx/a14-p0.md`, block `…T155126`, and its boot-A
  supplementary block) stays as a separate dataset labelled **"power source UNVERIFIED"**; it is not pooled.
  Done: block `a14p0-b1-s241206-20261206T181331` (same guest boot 47e1f5554d61f75bd71df99e9800eed5; AC online 1 and
  profile performance recorded before and after every trial), now the main result of `results/qnx/a14-p0.md`.
- **A13 pilot blocks:** power source UNVERIFIED (AC on-line at boot only). No change is made to the A13 results here;
  this audit is the record.
- **Containment:** the stopped block stays separate evidence labelled "power source likely battery (AC offline), not
  pooled"; the rerun and every later timing block carry the per-trial AC and profile readings.
