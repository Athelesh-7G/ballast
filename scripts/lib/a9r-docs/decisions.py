# A9r Task 1 + 2.4: renders the "A9 review decision" paragraphs (user decisions 2026-12-03, Prompt 16) and the
# VEHICLE_HARNESS e2e correction, with numbers read from results/logs/a8f-throttle-sanity.txt,
# results/qnx/a8f/e2e-all.json, results/qnx/a8f/e2e-changed-statements.jsonl and config/a9 sources.
# Blocks: @@P91@@ (P-A9-1), @@P92@@ (new P-A9-2), @@P81@@ (P-A8-1), @@P89@@ (P-A8-9), @@P87@@ (P-A8-7), @@VH@@.
import json, re, sys
T = open('results/logs/a8f-throttle-sanity.txt').read()
m = re.search(r"^a package_temp_mC \d+ throttle \{'0': \{'core_throttle_count': (\d+), 'package_throttle_count': (\d+)\}", T, re.M)
core0, pkg0 = m.group(1), m.group(2)
E = json.load(open('results/qnx/a8f/e2e-all.json'))
ch = [json.loads(l) for l in open('results/qnx/a8f/e2e-changed-statements.jsonl')]
dif = E['differences']
run = sorted({d['run'] for d in dif if d['run'] != '(pooled)'})
lc = [json.loads(l) for l in open('results/qnx/a8f/late-cycles.jsonl')]
late = [(x['run'], c) for x in lc for c in x['late_cycles']]
B = {}
B['P91'] = ("- **A9 review decision (user, 2026-12-03, Prompt 16): ACCEPTED (CONDITIONAL on the A10 Task 7 test).** Direction: each candidate service gets a per-service host directory "
            "`/data/ballast-cand/<service>/` on the target, created and chowned to the candidate's uid:gid (10:10) by the supervisor (root) at provisioning, and exposed through `config.mounts` "
            "(`container_path` `/data/telematics`, `host_path` the per-service directory). Plan §17 caveat: a config mount is a process-manager symbolic link to the host path with no read-only option, "
            "so the mount exposes that host path and isolation rests on file ownership and the network jail; the README-facing text must say so. If the test fails: stop, record the exact errors, list the options, no decision. "
            "The stray `/data/telematics` left on the target by the A9 native smoke test is approved for removal (A10 Task 7.1, non-recursive).")
B['P92'] = """## P-A9-2: candidate image names deviate from the §3.4 example (plan §3.4 `"image_ref": "local/telemetry:1.5.0"`)

- **Evidence:** `workloads/images.lock.json` holds one entry per image name (`image_ref = local/<name>:<tag>`, `scripts/build-container-image.sh`), so four versions of one service need four names: `local/telematics-agent-<variant>:<version>` (A9).
- **Decision (user, 2026-12-03, Prompt 16):** ACCEPTED as a deviation; carried into the A16 plan revision list."""
B['P81'] = (f"- **A9 review decision (user, 2026-12-03, Prompt 16): metric correction.** OBSERVED (`scripts/explain-late.py` → `results/qnx/a8f/late-cycles.jsonl`): earlier statements of an e2e maximum below the deadline used a FRESH-only maximum, which cannot show a miss: "
            + "; ".join(f"run `{r}` cycle {c['cycle']} became visible {c['lka_visible_minus_release_us']} µs after release (LATE, discarded)" for r, c in late)
            + ". The definition stays as ACCEPTED above (e2e_us = visible_us − release_us; the plan's §4A.2 text \"received by actuator_gw − release\" is superseded by this proposal); what changes is the cycle set. "
            "**Obligation:** every timing summary reports the e2e maximum and percentiles over ALL cycles that have an e2e value (late included), fresh-only as a secondary line, cycles never received as \"no e2e\", always next to the late and warning counts and their denominators "
            "(`scripts/lib/e2e_stats.py`; `scripts/analyze-harness.py` and `scripts/analyze-a8e.py` default `--e2e-mode all`).")
B['P89'] = (f"- **A9 review decision (user, 2026-12-03, Prompt 16): thermal obligation.** The `thermal_throttle` counters are cumulative since boot (CPU 0 `core_throttle_count` {core0}, `package_throttle_count` {pkg0} at the A8f sanity check, `results/logs/a8f-throttle-sanity.txt`); only the before/after delta during a run counts. "
            "Before the first A12 timing run: take an idle before/after delta over 60 s and a before/after delta over one keep-hot run, and report both. Throttling during A8e is [UNVERIFIED] (counters not recorded then); "
            "throttling can only add latency, so it cannot have created V1's zero-warning result, but the V0 and A1n tails could include it.")
B['P87'] = ("- **A9 review decision (user, 2026-12-03, Prompt 16): telemetry obligation.** A12 includes a pre-registered comparison of `lka_steer` with `ballast-telemetry` running and not running [ASSUMPTION], because C0 includes telemetry.")
st = lambda s: f"{s['p50']}/{s['p99']}/{s['p99.9']}/{s['max']}"
g = [k for k, v in E['groups'].items() if any(d['group'] == k for d in dif)]
B['VH'] = "\n".join(["", "### 15.10 Correction (A9r, user decision 2026-12-03, Prompt 16): e2e maxima were fresh-only", "",
  "The e2e statistics in §15.2–15.8 (and in the A8/A8b summaries) were computed over FRESH cycles only, so a LATE cycle whose command arrived after the deadline was left out of the maximum. "
  "From A9r on, e2e is reported over ALL cycles that have an e2e value (late included), with fresh-only as a secondary line and \"no e2e\" counted (P-A8-1 A9 review decision; `scripts/lib/e2e_stats.py`). Recomputed from raw (`scripts/analyze-e2e.py` → `results/qnx/a8f/e2e-all.md`):", ""]
  + [f"- OBSERVED: {d['group']} `{d['run']}` {d['stat']}: fresh-only {d['fresh_only']} µs, all cycles {d['all_cycles']} µs." for d in dif]
  + [f"- Every other group ({', '.join(k for k in E['groups'] if k not in g)}) is unchanged: no late cycle there has an e2e value.",
     f"- Statements that change (`results/qnx/a8f/e2e-changed-statements.jsonl`, {len(ch)}): " + "; ".join(f"{c['doc']}" for c in ch) + ". The texts above are kept as written (history); this note supersedes their e2e maxima. No earlier classification is changed here.", ""])
for k, v in B.items():
    sys.stdout.write(f"@@{k}@@\n{v}\n")
