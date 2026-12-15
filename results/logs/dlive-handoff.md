# D-live handoff (PROMPT 28, continued in PROMPT 29; keep current at every commit)

## Done
- Supervisor `supervisor/ballastd.c` (QNX, FIFO 70 on CPU 2, abilities PRIORITY/SCHEDULE/SIGNAL locked; real core step;
  journal on /data with fsync; evidence from the actuator_gw telemetry ring), helper `supervisor/ballast-eff.sh`
  (qcmctl at SCHED_OTHER 10), HAM launcher `supervisor/ham_launch.c`, build `scripts/build-ballastd.sh` -> build/dlive/.
- Runner `scripts/dlive-run.sh setup|run`, replay builder `scripts/dlive-replay.py RAWDIR OUT.json`,
  table `scripts/dlive-summary.py` -> results/qnx/dlive-summary.md, denominators check `scripts/dlive-denominators.py`.
- R1 matched pairs m1, m2; R2 cpu1 (rolled back) and cpu3 (promoted, WATCH); R3 rejected.
- PROMPT 29: R4 attempt a3 (dl-r4-bal-c1-a3-145352) LIVE: HAM CONDDEATH restarted the SIGKILLed supervisor once; it
  ran core_recover, NOTE recovery + DECISION rollback reason=recovery, contained, stopped, ROLLED_BACK; 1.4.0 unchanged.
  Attempts a1 (ham_attach EINVAL) and a2 (CONDABNORMALDEATH, no restart) kept as evidence.
- PROMPT 29: R5 (dl-r5-bal-c3-m1-145523) LIVE: rc2 on CPU 3 reached COMMITTED with manifest-only demo values
  hold_down_s 5, rollback_window_s 10 (plan defaults 10 and 60); route_switch and remove_previous SIMULATED.
- PROMPT 29: denominators: every "x/2000" is the real count of lka_steer cycles (actuator_gw.csv rows, 10 ms period) in
  the 20 s window [candidate START, +20 s); verified from raw files (results/logs/dlive-denominators.txt).
- PROMPT 29: demo tooling `scripts/proof-card.sh`, `scripts/demo-live.sh ballast|readiness-only` (smoke logs
  results/logs/proof-card-smoke.txt, results/logs/demo-live-smoke-ballast.txt).

- PROMPT 29: docs (README, docs/CLAIMS.md, docs/ARCHITECTURE.md, docs/REPLAY_SCHEMA.md, site/) state R4/R5 and every
  count with its cycle denominator and window in seconds; cockpit/dist rebuilt (14 replays, 0 rejected); the browser
  smoke page (cockpit/dist/test/smoke.html, headless Firefox over a localhost server; node is not installed) showed
  PASS lines for every replay incl. R4 a3 and R5.

## PROMPT 30 (final build) status: keep current
- Owner split: subagent "cockpit" owns cockpit/ and site/ (UI pass, Brief A); the main agent owns supervisor/, tools/,
  scripts/, results/, replay/runs/, README.md, docs/ and runs every git add/commit.
- E1 DONE (code + one live check): supervisor/ballast_rm.c (+ .h), /dev/ballast/{status,journal,events}, read-only
  (no operator-abort event in the core: no ctl path); tools/ballastctl.c (status|journal|events|wait|poll);
  build in scripts/build-ballastd.sh; runner `--reader` (implies `--resmgr`; the resmgr is OPT-IN after the check).
  Live check run dl-r1-bal-c1-e1rm-162547 (ran with the resmgr default-on build; same code path as --resmgr):
  replay/runs/dl-r1-bal-c1-e1rm-162547.json; phase split results/logs/e1-decision-path.txt.
- E3 DONE: tools/journal-replay-check.py RAWDIR [OUT] (+ tools/jdump.c) -> results/qnx/journal-replay-check.md.
- E2 R6 DONE in attempt 1: dl-r6-bal-c1-a1-162858 (replay/runs/, summary R6 table, results/logs/r6-a1-journal-records.txt).
- E4 docs: README (R6/E1 rows, replay paragraph, Proof row, Next, Limits), docs/CLAIMS.md, docs/ARCHITECTURE.md
  (/dev/ballast + thread layout), scripts/proof-card.sh (/dev/ballast + ballastctl status; smoke
  results/logs/proof-card-smoke-p30.txt, results/logs/e1-resmgr-smoke.txt). Story URLs pending the subagent.
- Cockpit UI pass DONE and committed (subagent; smoke SMOKE PASS, 0 FAIL of 160; screenshots untracked in
  results/logs/ui-screens/). README lists ?story=r1..r6 and ?present=1. Known UI nits: one truncated run chip, a few
  grey minor timeline labels touch in R6/A-B, r3 story only ~4 s, pipeline has no ROLLBACK step highlight.
- E5 DONE: fresh-clone make verify-host at a8e4204: all 13 steps PASS, wall 896.4 s (nice 19, 4 CPUs);
  results/logs/p30-verify-host-clone.txt. Next: the user reviews and pushes.

## PROMPT 31 (final pass, 15 Dec 2026): keep current
- Split: subagent "cockpit" (cockpit/, site/, docs/img/ hero renders), "codelab" (docs/codelab/, the target until
  "target free"), "auditor" (read-only, results/logs/audit-p31.md, untracked); main agent owns README, docs/CLAIMS.md,
  docs/ARCHITECTURE.md, scripts/, results/, root files and every commit.
- Pages: root index.html (relative redirect to site/index.html) and .nojekyll committed. LICENSE is standard Apache-2.0.
- README: "For reviewers" block after the first paragraph; "Evidence at a glance" and the first-commit line are generated
  by scripts/readme-glance.py (--write / --check) from results/qnx/dlive-summary.md and git log. Build and run opens
  with QNX version, target and toolchain. Public URL (P32): https://ballast-qnx.vercel.app (Vercel serves the repo root;
  redeploys on every push to main).
- Claims: journal replay wording names the two non-identical runs (t1-135634 config digest; r2-c3-m1-140515 m1
  30000754 vs 30000752 us); 16 journals = 12 replay/runs + 4 trial runs; resmgr opt-in with the reason.
- Audit (results/logs/audit-p31.md, untracked): 12 MUST-FIX, 9 SHOULD-FIX; applied all MUST-FIX (README/CLAIMS/ARCHITECTURE
  by the main agent, Cockpit/site by the subagent) and S1-S7; not applied: S8 (CLAIMS row already says informal, wording
  extended), S9 (tick overruns: new numbers, not traced in this pass). Two guest boots (R1-R5; R6+E1); mirror_ctl is
  judged in the simulator only; R5 is "rc2 placed on CPU 3", not "healthy".
- Codelab committed (docs/codelab/, logs results/logs/codelab-*.txt; pass 2 from a fresh shell passed).
- Target after PROMPT 31: proof-card (results/logs/proof-card-p31.txt, 24 lines, <= 100 cols); demo-live ballast run
  twice back to back without cleanup (results/logs/demo-live-p31-run1.txt, run2) both rc 0 ROLLED_BACK; SUMMARY line
  was > 100 cols, split into 3 lines in scripts/demo-live.sh, verified in run3 (17 lines, max 80 cols). Rollback
  reasons: run 1 evidence_fail, runs 2 and 3 protected_evidence_unknown (order corrected in P32; explained in
  results/logs/p32-demo-reason.md). Target left with 1.4.0
  Running (08cb8e4dd267), no candidate, no ballastd.
- M5: fresh-clone make verify-host at f0b5af9: all 13 steps PASS, wall 886.5 s (nice 19, CPUs 8-11);
  results/logs/p31-verify-host-clone.txt (full output untracked: p31-verify-host-clone.full.txt). Next: user pushes.
- Commit trailers a675fdc..f0b5af9 have a blank line between Co-Authored-By and Claude-Session (not amended).
- Hygiene: secrets scan 0 real hits (7 audit logs only contain the scan patterns); personal paths only in 73 older
  results/logs files; no SDK files, no tars/images, results/raw 89 files (9 a6, 80 a7), no file > 5 MB.

## PROMPT 32 (15 Dec 2026): keep current
- Cockpit (subagent): fit-to-window design stage, A/B identity, Details panel, story line, provenance chip, URL state,
  Simulator tab; hero renders in docs/img/ re-rendered.
- Main agent: README/site/CLAIMS use https://ballast-qnx.vercel.app; front-door wording without "not prevention";
  README Limits timing sentence generated by scripts/readme-glance.py (limit markers); demo reason note
  results/logs/p32-demo-reason.md (untracked) and one README sentence; relative-link check results/logs/p32-link-check.txt.

## Pending (PROMPT 29)
- DONE: docs/CODELAB.md (T5; commands not run in PROMPT 29 are marked untested).
- Fresh-clone make verify-host at the final commit (see results/logs/dlive-p29-verify-host-clone.txt).

## Exact next commands
    scripts/pin-qemu.sh --verify                    # must say TIMING-READY
    scripts/build-ballastd.sh && scripts/dlive-run.sh setup
    scripts/dlive-run.sh run --scenario R4 --policy ballast --cpu 1 --kill-in-validate --tag aN --max-s 52
    scripts/dlive-run.sh run --scenario R5 --policy ballast --cpu 3 --tag mN --dur 58 --max-s 50 --observe-s 5 \
        --hold-down-s 5 --rollback-window-s 10
    python3 -I scripts/dlive-replay.py results/raw/dlive/<run_id> replay/runs/<run_id>.json
    python3 -I scripts/dlive-summary.py
    scripts/proof-card.sh ; scripts/demo-live.sh ballast
    nice -n 19 taskset -c 8-11 python3 -I cockpit/build.py     # only when no live run is active

## Setup state on the target (per boot)
- Previous version: pod ballast-dl-pod-prev + container ballast-dl-prev140 (1.4.0, mask 0x8), created with
  scripts/lib/a7ctr.sh helpers (a7_pod_create / a7_ctr_create, args from candidate-configs.py --args 140 0x8 POD_ID),
  then `qcmctl container start ballast-dl-prev140`. Never removed by the runner.

## Known issues
- Harness duration must stay <= 63 s (record capacity); --dur 100 makes every harness process exit 2.
- Readiness-only arm never reaches COMMITTED inside the run with the plan defaults (hold_down_s 10, rollback_window_s 60).
- MODE samples are often ignored as mode_stale (journal NOTE); harmless, not investigated.
- route_switch and remove_previous are SIMULATED (no proxy); labelled in log, journal trace and replay JSON.
- CONDDEATH also fires on a normal exit: ham_launch detaches on ev=EXIT; a restart racing the detach exits with
  recovery_refused (no effects).
