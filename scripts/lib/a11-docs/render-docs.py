#!/usr/bin/env python3
"""scripts/lib/a11-docs/render-docs.py: A11 (Prompt 17) documentation blocks, rendered ONLY from
results/qnx/a11/summary.json (scripts/a11-summary.py), workloads/images.lock.json, results/logs/a11-tamper.txt and
results/logs/a11-resume-target-listing.txt, so no measured number is typed by hand. Prints blocks
@@FACTS@@ (docs/PLATFORM_FACTS.md rows), @@PCP_A91@@ (P-A9-1 A11 block), @@PCP_A111@@ (new proposal P-A11-1),
@@CLAIMS@@ (docs/CLAIMS.md rows). Run from the repo root."""
import json, re, sys

S = json.load(open("results/qnx/a11/summary.json"))
L = json.load(open("workloads/images.lock.json"))["images"]
TAMP = open("results/logs/a11-tamper.txt").read()
T4, R4, R5, V = S["task4_p_a9_1"], S["task5"]["rc4"], S["task5"]["rc5"], S["task7_vmode"]
X, Y = T4["X"], T4["Y"]


def a(v):
    return v["steps"][0]


def cache(v):
    c = a(v)["cache_in_container"]
    return f"errno {c['errno']} ({c['error']}) at `{c['where']}`"


def link(v):
    l = a(v)["rootfs_link"]
    return f"`<rootfs>{l['path_in_rootfs']} -> {l['target']}` ({l['mode']}, {l['owner']})"


mounts = lambda v: json.dumps(a(v)["bundle_data_mounts"])
SRC = "`results/qnx/a11/summary.json` (`scripts/a11-summary.py`)"
off = re.search(r"^offset (\d+) \(0x[0-9a-f]+\): member (\S+) \(first bytes (\w+)\)", TAMP, re.M)
byt = re.search(r"^byte (0x\w+) -> (0x\w+); cmp: (\d+) byte\(s\) differ", TAMP, re.M)
psha = re.search(r"^pristine sha256 (\w+)", TAMP, re.M).group(1); tsha = re.search(r"^tampered sha256 (\w+)", TAMP, re.M).group(1)
res = open("results/logs/a11-resume-target-listing.txt").read()
boots = (X["boot_id"], V["boot_id"])
tmp_persist = "/tmp/ballast_a10:" in res and boots[0] != boots[1]
B = {}
B["FACTS"] = "\n".join([
 f"| **A11 same-path candidate data mount (P-A9-1 retest, functional):** variant X host dir = container path `{X['host_dir']}`, variant Y `{Y['host_dir']}`; each created by root and chowned 10:10 ({a(X)['host_dir_listing'].split()[0]} {':'.join(a(X)['host_dir_listing'].split()[2:4])}); bundle mounts X {mounts(X)}, Y {mounts(Y)}; the rootfs holds a link to the SAME absolute path: X {link(X)}, Y {link(Y)}. Inside the container (uid 10) the agent's first step failed: X {cache(X)}, Y {cache(Y)}; the host dir stayed empty (v1/cache.dat {a(X)['v1_cache_facts']}). SUPPORTED INFERENCE: the link target is resolved inside the container root, where it names the link itself (ELOOP); A10's different-path mount resolved to a missing path (errno 2); A7 saw the same errno 90 for `mkdir` under the `/dev/socket` link, which serves socket I/O. Mechanism `[UNVERIFIED]` | [MEASURED] E-Q | {SRC} → `task4_p_a9_1`; logs `{X['log']}`, `{Y['log']}`; driver `scripts/a11-validate.sh` | 2026-12-04 |",
 f"| **A11 container whose process aborts at start (rc4):** `qcmctl container start` exit {R4['start_exit']}; state {R4['state_text']}; `qcmctl container status -O json` `status.exit_code` {R4['status_exit_code']} with annotation `com.qnx.containers.container.status.signaled` = {R4['status_signaled']} (SUPPORTED INFERENCE: exit_code holds the signal number, SIGABRT = 6, when signaled = 1); `qcmctl container logs` kept the line printed (and flushed) before `abort()`; no process left | [MEASURED] E-Q | {SRC} → `task5.rc4`; log `{R4['log']}` | 2026-12-04 |",
 f"| **A11 vehicle-mode source and `mirror_ctl` status section on the target (functional, no timing claim):** `vmode set` printed the plant's confirmation {', '.join(f'{x['mode']} mode_seq {x['mode_seq']} (+{x['confirm_us']} µs, one sample each)' for x in V['vmode_set'])}; plant rows PARKED {V['plant_rows']['parked']} with max abs v {V['plant_rows']['parked_max_abs_v']}, DRIVE {V['plant_rows']['drive']} with min v {V['plant_rows']['drive_min_v']}; lka inactive in {V['lka_rows']['inactive_in_parked_window']} of {V['lka_rows']['in_parked_window']} cycles inside the PARKED window and {V['lka_rows']['inactive_outside_parked_window']} outside; gw fn_state {V['gw_rows_in_parked_window']['fn_state_values']} with applied δ max abs {V['gw_rows_in_parked_window']['max_abs_applied_delta']} in that window. `vstatus` (read-only map) read the mirror heartbeat {V['mirror_heartbeat']['running'][0][0]} → {V['mirror_heartbeat']['running'][1][0]} while running; after SIGTERM {V['mirror_heartbeat']['after_stop'][0][0]} → {V['mirror_heartbeat']['after_stop'][1][0]}, state {V['mirror_heartbeat']['after_stop'][1][1]}, alive {V['mirror_heartbeat']['after_stop'][1][2]}, age {V['mirror_heartbeat']['after_stop'][0][3]} → {V['mirror_heartbeat']['after_stop'][1][3]} µs, stale {V['mirror_heartbeat']['after_stop'][0][4]} → {V['mirror_heartbeat']['after_stop'][1][4]}. Telemetry {V['telemetry']['records']} records, violations {V['telemetry']['violations_total']}; plant records carrying mode or mode_seq {V['telemetry']['plant_records_with_mode_or_mode_seq']} (plan §4A.6; P-A11-1) | [MEASURED] E-Q | {SRC} → `task7_vmode`; log `{V['log']}`; driver `scripts/a11-vmode.sh` | 2026-12-05 |",
 f"| **Target `/tmp` survives a guest restart:** after the restart (boot id `{boots[0][:8]}…` → `{boots[1][:8]}…`) the A10 staging files under `/tmp/ballast_a10/` (dated before the restart) were still present; cleanup of target staging dirs cannot rely on a reboot | [MEASURED] E-Q | `results/logs/a11-resume-target-listing.txt` | 2026-12-05 |" if tmp_persist else "",
 f"| **`docker save` layer blob is gzip-compressed on this host (E-H):** in `{L['telematics-agent-150']['archive']}` the largest member `{off.group(2)}` starts with bytes `{off.group(3)}`; `scripts/make-tampered.sh` therefore flips a byte in the compressed layer payload (offset {off.group(1)}, {byt.group(1)} → {byt.group(2)}, cmp: {byt.group(3)} byte differs; pristine sha256 `{psha[:16]}…`, tampered `{tsha[:16]}…`) | [MEASURED] E-H | `results/logs/a11-tamper.txt` | 2026-12-04 |",
])
B["FACTS"] = "\n".join(l for l in B["FACTS"].split("\n") if l)
B["PCP_A91"] = "\n".join([
 f"- **A11 test (Prompt 17 Task 4, 2026-12-04, E-Q, functional): FAILED in both variants; each ran once and stopped at its first failed check (step a).** Variant X: host dir = container path `{X['host_dir']}` (root `mkdir -p` + `chown 10:10`); 1.4.0 started (Running, uid 10) but {cache(X)}; rootfs {link(X)}. Variant Y: `{Y['host_dir']}` on both sides; the same failure: {cache(Y)}; rootfs {link(Y)}. The host dir stayed empty in both (v1/cache.dat {a(X)['v1_cache_facts']}). OBSERVED (`{SRC}` → `task4_p_a9_1`; logs `{X['log']}`, `{Y['log']}`; driver `scripts/a11-validate.sh`). SUPPORTED INFERENCE: the pathmanager-symlink target is resolved inside the container root, so a different path is missing (A10, errno 2) and the same path names the link itself (A11, errno 90 ELOOP). Steps b–d did not run. **Deviation:** variant Y passed `TA_DATA_BASE=/data/ballast-cand` (the agent appends `/telematics`, so its data path equals the mount) instead of the decision's literal `/data/ballast-cand/telematics`; the failure is at the link itself, which both values traverse (SUPPORTED INFERENCE: the outcome does not depend on it). Both host dirs were removed afterwards (non-recursive; `results/logs/a11-cleanup-data-*.txt`, A11 Task 8). Consequence: the 2.0.0 migration was not run on the target; it is covered by host tests only (`tests/candidates/test_ta_a11.c`).",
 "- **Options after the A11 retest (none applied; user decision needed):**",
 "  - (b) a data directory inside the image owned by uid 10. Cost: `scripts/build-container-image.sh` must emit one uid-10 directory in the otherwise `--owner=0` deterministic rootfs tar; data does not survive a version change, so the §4A.4 migration and \"rollback on its own data\" (scenario 13 check) cannot be shown on the target; needs a plan change for scenario 13.",
 "  - (c) the QNX-documented persistent-volume pattern for QNX Containers 1.0, if any. Cost: research of the mount types qcmgr supports (`render-config.py` sets no type; qcmgr chose `pathmanager-symlink` in A7, A10 and A11) and one functional retest; existence `[UNVERIFIED]`; no agent change if it exists.",
 "  - (d) a relative link target, or `/data` mounted as a whole. Cost: whether qcmgr accepts a relative host path is `[UNVERIFIED]`; `/data` at the same path should loop like X and Y (SUPPORTED INFERENCE), and at a different path it would expose the whole host `/data` (including `/data/var/lib/containers`) to uid 10: not preferred.",
 "  - (e) added `[UNVERIFIED]`: a filesystem mounted at its own path-manager prefix (as `/dev/socket` is a resource-manager prefix, which A7 showed reachable through the same kind of link), e.g. a dedicated fs mount at a new top-level prefix, then the same-path mount. Cost: an image snippet change (`image/snippets/`, rebuild wipes `/data`) and one retest; it is the only option suggested by the observed difference between `/dev/socket` and `/data` paths.",
 "- **Status:** OPEN (Claude Code, 2026-12-04, after the failed A11 retest)."])
B["PCP_A111"] = "\n".join([
 "## P-A11-1: the vehicle mode and its sequence are not in the telemetry stream (plan §4A.6 plant record; Prompt 17 Task 7 \"mode and sequence appear in the telemetry stream\")",
 "",
 f"- **Evidence (A11 Task 7, E-Q):** the plan §4A.6 plant record is `plant_ts_us, plant_age_ms, plant_lag, e_y, e_psi, s, delta_applied, tlc_ms`; the implementation follows it: the ring record `bv_tele_plant` carries `mode`, but `tl_frame_plant` does not emit it and the receiver contract (`scripts/lib/telerecv.py`) lists the eight fields. Run `{V['run']}`: {V['telemetry']['records']} records, violations {V['telemetry']['violations_total']}, plant records with mode or mode_seq {V['telemetry']['plant_records_with_mode_or_mode_seq']}. The mode and `mode_seq` ARE published in shared memory as plan §992 states and were read back by `vmode get` and `vstatus` ({SRC} → `task7_vmode`).",
 "- **Conflict:** Prompt 17 Task 7 asks for the mode and sequence in the stream; the plan's data contract has neither. Per the standing rule the plan value was kept (no stream change in A11).",
 "- **Impact:** the Cockpit causal timeline and the F-19/F-19b \"mode trace\" evidence need the mode next to the steering records; today only shared memory and the supervisor (step D) see it.",
 "- **Options (none applied):** (a) add `mode` and `mode_seq` to the plant record (§4A.6 change; `bv_tele_plant` gains `mode_seq`; framer, receiver contract and tests change; repeated at the plant record rate); (b) a separate `vehicle_mode` record that `ballast-telemetry` emits when it reads a new `mode_seq` from the plant section (read-only; low volume; the contract gains one kind); (c) no stream change: take the mode trace from the supervisor journal's rollout events (mirrored into the stream per §4A.6), sampled only when the supervisor reads it.",
 "- **Recommendation `[ASSUMPTION]`:** (b).",
 "- **Status:** OPEN (Claude Code, 2026-12-05)."])
B["CLAIMS"] = "\n".join([
 f"| A11 1.5.0-rc4 terminates by `abort()` at startup after one fatal line and never serves: state {R4['state_text']}, exit_code {R4['status_exit_code']} with signaled {R4['status_signaled']}, /health unreachable, no process left | `results/qnx/a11/summary.md` (Task 5) | `scripts/a11-validate.sh rc4` then `scripts/a11-summary.py` | E-Q functional | one run; no timing claim |",
 f"| A11 1.5.0-rc5 serves /version (200) but /health answered 503 with `{{\"ready\":false,\"reason\":\"not_ready\"}}` in {R5['health_window']['exact_503_body']} of {R5['health_window']['polls']} polls over {R5['health_window']['span_s']} s, and stops cleanly | `results/qnx/a11/summary.md` (Task 5) | `scripts/a11-validate.sh rc5` then `scripts/a11-summary.py` | E-Q functional | one run; 1 s polling |",
 "| A11 2.0.0's v1 → v2 migration never writes under v1, is idempotent, and an interruption after any of its three steps leaves no v2 and is redone cleanly on the next start | `tests/candidates/test_ta_a11.c` | `scripts/test-candidates.sh` | E-H host test | host only: not run on the target (P-A9-1 OPEN) |",
 f"| A11 a package whose archive differs by one payload byte from the pinned one is refused: the recomputed sha256 differs from the manifest's pristine digest (fail closed) | `results/logs/a11-make-manifests.txt`, `results/logs/a11-tamper.txt` | `scripts/make-tampered.sh` then `scripts/make-manifests.sh --clean` | E-H host | host-side check; the supervisor's CHECK is step D |",
 f"| A11 vehicle mode: `vmode` PARKED/DRIVE published by the plant with an increasing mode_seq; v = 0 and LKA inactive in PARKED; the `mirror_ctl` heartbeat advances while it runs and stops, with growing age and stale = 1, after it stops | `results/qnx/a11/summary.md` (Task 7) | `scripts/a11-vmode.sh run` then `scripts/a11-summary.py` | E-Q functional | one run; no timing claim |",
 f"| A11 a same-path config mount does not give a non-root candidate a usable data directory ({cache(X)} in both variants); P-A9-1 stays OPEN | `docs/PLATFORM_FACTS.md` A11 data-mount row | `scripts/a11-validate.sh prepare X; scripts/a11-validate.sh datadir X` | E-Q functional | one run per variant |"])
for k, v in B.items():
    sys.stdout.write(f"@@{k}@@\n{v}\n")
