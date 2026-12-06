# Host verification: `make verify-host`

`make verify-host` runs `scripts/verify-host.sh`. It runs 13 steps in a fixed order and stops at the first step that
fails. For each step it prints one line, `# verify-host: step N <name>: PASS|FAIL (<s> s)`. After step 11 it also
prints one `#   props seeds A..B: failing runs per property: P-1=<n> P-1_pass_with_unknown=<n> …` line per
`test_props` run, so the runs with a BI-11 PASS_WITH_UNKNOWN (Q-44) are visible and never hidden inside a PASS. The last line of the
runner is machine-readable: `# verify-host: PASS`, or `# verify-host: FAIL <N> <name>`. The runner's exit code
matches it: 0 for PASS, 1 for FAIL, 2 for a usage error. `make verify-host` exits 0 on PASS. On FAIL it exits 2,
which is make's code for any failed recipe, and after the runner's last line it adds its own
`make: *** … Error 1` line on stderr. Each step's full output goes to `build/host/verify/stepNN-<name>.log`, which git ignores. A failed
step also prints its last 25 log lines.

Evidence class: everything here is **E-H**, the host build with gcc and the simulated clock. No step runs on QNX,
QEMU or the target, and no step measures time on any platform.

`scripts/verify-host.sh --simulate-fail N` tests the runner itself. Every step becomes a no-op that passes, except
step N (0 means none), which fails. `tests/scripts/test_verify_host.sh` uses this to check the step order, the stop
at the first failure, the final line and the exit code. Step 5 runs that test, so the runner is checked on every
run. `B2_BASE` (default `55538aa`, the last B1 commit) sets the start of the range for step 4.

## Steps

| # | Step | Runs | Proves | Does NOT prove | Runtime (clean run after B2-11, s) |
|---|---|---|---|---|---|
| 1 | purity | `scripts/check-core-purity.sh` for `core/`, `--module parse`, `--module sim`; `tests/scripts/test-check-core-purity.sh` | The three portable libraries include only the allowed C11 headers and call no clock, I/O, allocation or OS function (plan §5, §16.2). The gate's own tests show that it detects each violation class. | That the code is correct. That an indirect effect through a function pointer is pure: pointers are allowed, and the simulator's observer is test code. | 5.2 |
| 2 | spec-trace | `make check-spec-trace` (checker tests, then `scripts/check-spec-trace.py`) | Every plan §6.3 row maps to a T-row. Every T-row has a plan_ref and a positive and a negative test that exist and are registered. Every BI is classified. Every MANIFEST_FORMAT and JOURNAL_FORMAT rule has registered positive and negative tests. | That a named test actually checks what its row says. That review is a human task. | 0.9 |
| 3 | lock-diff | `tests/scripts/test-lock-diff.sh` | The lock diff printed by the image builder uses repo-relative labels and leaks no absolute home path (B1 Task 1.2). | Anything about the images themselves (built on the host, outside this run). | 0.1 |
| 4 | personal-paths | `tests/scripts/test-find-personal-paths.sh` (the scanner's own test, including the guest-path exemption); `scripts/find-personal-paths.sh` (exact QNX guest paths `/data/home/root` and `/data/home/qnxuser` exempt, PROMPT 23-B D1), filtered to the tracked files changed in `B2_BASE..HEAD` or in the working tree | No file added or changed in B2 contains a personal home-directory path. | The rest of the repository. Older files with known hits are tracked in `docs/PUBLIC_CLEANUP.md`. Secrets are covered by the range audit, not here. | 0.1 |
| 5 | unit-tests | `make test-vehicle` (A8 harness logic); `make test-core test-core-san`; `test_prng` and `test_sim`, strict and ASan+UBSan; the PRNG KAT values of `tests/scripts/prng_kat.py` appear in `test_prng.c`; `tests/scripts/test_verify_host.sh` | Every unit test passes, with and without sanitizers. The core rows T-01…T-81 pass, each with a positive and a negative test. The B1 golden traces match byte for byte. The simulator machinery tests of `test_sim` (SIM_SPEC rules listed in `docs/TRACE.md`) pass. The PRNG matches an independent Python implementation. | QNX behaviour, timing, or the harness on the target. The sanitizers cover only the paths the tests reach. | 81.2 |
| 6 | parser-differential | `test_manifest` strict and ASan+UBSan; `make sim-manifests-check`; `tests/scripts/test_manifest_templates.py`; `scripts/manifest-differential.py --extra-corpus tests/corpus/manifest` | Rules M-1…M-23 hold. The derived simulator manifests are unchanged. The C parser agrees with `scripts/lib/manifest_check.py` on the Task 4 inputs (9 templates, hand-written negatives, the §10 mutation set, with the per-template counts checked against the format document) and on the checked-in fuzz corpus: no input is accepted by C and refused by Python, and every C-only refusal is a documented §9 row. | That both implementations read the plan correctly. They have one author, so a shared misreading would not show. | 10.6 |
| 7 | journal | `test_journal` strict and ASan+UBSan; the configuration-digest KAT values of `tests/scripts/journal_digest_kat.py` appear in `test_journal.c` | Rules J-1…J-29 hold. The reader accepts the CLEAN, EMPTY and TORN prefixes and refuses everything else (truncation at every offset, a bit flip at every bit). Real core output round-trips. The digests match an independent implementation. | fsync durability on a real filesystem or on QNX (step D, P-A7-3). | 4.7 |
| 8 | fuzz-quick | `make fuzz-quick`: the fuzzer self-test, then corpus replay and seeds 1..4 × 5000, under ASan+UBSan and strict | Under the sanitizers, the manifest parser and journal reader do not crash, do not touch memory out of bounds, and do not break their oracles (M-23 re-check, prefix rule) on the corpus and the seeded mutations. | Robustness beyond the inputs that were tried (`make fuzz-long` is the larger run). | 9.8 |
| 9 | sim-determinism | `make sim-determinism` | With seed 1, every scenario id (`sim --list`) under both policies gives three byte-identical traces (strict twice, ASan+UBSan once), and a campaign gives the same summary twice (S-1). | That the simulated world matches QNX. | 5.1 |
| 10 | scenarios | `test_sim_scenarios` strict and ASan+UBSan (54 rows × 50 seeds); `make sim-golden` (5 golden traces regenerated byte for byte, side-by-side script); `make sim-sweep` (the R3 Q-42 healthy-rollout sweep, seeds 1..200) | The plan §15 scenarios and §9.2 sim-injectable faults reach their expected outcomes on 50 seeds each. The goldens have not drifted. The side-by-side script finds the first diverging step. No healthy candidate is rolled back in the sweep. | The QNX-only rows of §9.2. Reaction times on a real clock: every window is in simulated time (S-34). | 56.0 |
| 11 | props | `make props-p8` (B1 example traces before and after, 3 core versions); `make props` (P-0…P-9 on seeds 1..100 strict, 1..20 under ASan+UBSan) | P-8: the B1 examples are unchanged by B2. P-0…P-9: the properties of SIM_SPEC §12 hold over the plain and adversarial campaigns and every named scenario. From C-17, P-7 also crashes every recovery after each record it writes (real journal writer and reader), resumes it, crashes each resumed recovery again, and requires the uninterrupted terminal result on every run (cap 50000 recovery runs, counts printed). P-1 (invariant FAIL = 0) uses the observation-based BI-11 (Q-44); its PASS_WITH_UNKNOWN runs are counted and printed apart. | Liveness beyond the 400 s simulated limit. Seeds outside the range (`make props-long` runs 1..2000). That every rollback item was confirmed: a run with a BI-11 PASS_WITH_UNKNOWN (an UNCONFIRMED `timeout` or `error` item) passes P-1 and is only counted. | 45.1 |
| 12 | coverage | `scripts/coverage.sh --summary` | Per-file and per-module line coverage of `core/`, `parse/` and `sim/` by all of the above. The counts can be compared with `docs/COVERAGE_CLASSIFICATION.md`. | Branch coverage. That a line that ran had its result checked. | 73.4 |
| 13 | ref-model | `make ref-check` (`tests/ref/run.sh`): the SPEC examples, simulator scenarios (seeds 1-2) and campaigns (seeds 1-40, plain and adversarial), the fuzz-corpus manifest the parser accepts, and the bounded explorer (depth 3, `tests/ref/explore.py`), each run through the real core (`tests/ref/refdrv.c`, BI-1…BI-13 evaluated on every step) and the SPEC-only Python model (`tests/ref/refmodel.py`); the driver must reproduce the simulator's own core lines; the harness self-test. From C-13, recovery (`core_recover`, SPEC §12.8): one recovery sequence per journal prefix of the journal corpus, of every scenario and campaign run (through the real reader, J-28), and of every explorer branch, plus every prefix of the journals the recovery runs wrote (a second crash); `tests/ref/recprefix.py --check` must equal the reader on the simulator runs. From C-17 (Q-57 (b), SPEC §12.8 RV-10): the RECOVER line carries the rollback-kind DONEs, and the source **interrupted recovery** (`ir0`, `ir1t`, `ir1`, `ir2t`, `ir2`): each recovery with successful completions, a crash after every record it wrote, resumed, and a second crash after every record of each resumed recovery; `recprefix.py --conv` must find every resumed result identical to its parent's | The core's trace equals the trace of an independent re-derivation from the SPEC text, byte for byte, on every sequence, outside the PENDING list (only PD-2, the step D adapter part of Q-50, remains; nothing is excluded), and no invariant fails on any reached state, BI-7 included on every recovery step (`docs/REFMODEL.md`). | That the SPEC is right: the model is written by the same model family as the core (common-mode errors in the SPEC are not caught); the recovery part was modelled by the session that wrote `core/src/recover.c`. Recovery: the RV-8 refusals (unit tests only), the actual container and proxy state, boot ids, descriptors and the crash points CP-1…CP-18 (step D), whether re-applied containment and a repeated restore or stop are safe on the target (step D/E); `failed` DONE values in a recovery in progress (unit tests only: the sources reach `ok` and `timeout`); the explorer, second-crash and interrupted-recovery sources run each distinct recovery input once (RV-7), so they cover the inputs, not the crash timing, and a deduplicated resumed input is compared with one parent only. | 44.7 (C-17 working tree, `results/logs/stepc-q57-verify-host-c17tree.txt`; was 40.1 at C-14, `results/logs/stepc-recovery-r5-verify-host-tree.txt`; the recovery comparison of C-13 adds 5.0 and 5.4 s, `results/logs/stepc-recovery-r5-refcheck-runtime.txt`) |

## Current result: PASS (PROMPT 25 R5, after C-14)

Working tree at 6fcbbfa (`results/logs/stepc-recovery-r5-verify-host-tree.txt`): all 13 steps PASS, `# verify-host:
wall 155.9 s`, `# verify-host: PASS` (an incremental build in an existing tree; step 13 `ref-model: PASS (40.1 s)`).
The fresh-clone run after the last commit of PROMPT 25 is written to `results/logs/stepc-recovery-r5-verify-host-clone.txt`
(created after that commit, so not part of it; its result is in the PROMPT 25 report).

The step 4 FAIL recorded in step C (PROMPT 23 C7, `results/logs/stepc-c7-verify-host-tree.txt`: QNX guest paths in
`docs/PLATFORM_FACTS.md`) was resolved by the exact guest-path exemption of PROMPT 23-B D1 (step 4 row above).

## Last PASS (B2)


The clean run after B2-11 (`results/logs/b2-verify-host-q44.txt`), pasted:

```
# verify-host: step 1 purity: PASS (5.2 s)
# verify-host: step 2 spec-trace: PASS (0.9 s)
# verify-host: step 3 lock-diff: PASS (0.1 s)
# verify-host: step 4 personal-paths: PASS (0.1 s)
# verify-host: step 5 unit-tests: PASS (81.2 s)
# verify-host: step 6 parser-differential: PASS (10.6 s)
# verify-host: step 7 journal: PASS (4.7 s)
# verify-host: step 8 fuzz-quick: PASS (9.8 s)
# verify-host: step 9 sim-determinism: PASS (5.1 s)
# verify-host: step 10 scenarios: PASS (56.0 s)
# verify-host: step 11 props: PASS (45.1 s)
#   props seeds 1..100: failing runs per property: P-1=0 P-1_pass_with_unknown=31 P-2=0 P-3=0 P-4=0 P-5=0 P-6=0
#   props seeds 1..20: failing runs per property: P-1=0 P-1_pass_with_unknown=31 P-2=0 P-3=0 P-4=0 P-5=0 P-6=0
# verify-host: step 12 coverage: PASS (73.4 s)
# verify-host: wall 292.2 s
# verify-host: PASS
# wall-clock (time): 292.20 s
```

At B2-11 all 12 steps (step 13 did not exist yet) passed. P-1 has no FAIL; the runs with a BI-11 PASS_WITH_UNKNOWN are printed on the same line (Q-44:
an UNCONFIRMED rollback item is not a pass, and zero FAIL does not mean that every item was confirmed). The two lines
show the same count because both runs include the named scenarios on seeds 1..10, and `test_props 1..20` alone
also prints 31, so the campaign seeds 21..100 add none (SUPPORTED INFERENCE from `results/logs/b2-props-q44.txt`,
which also has the 1..2000 count, `P-1_pass_with_unknown=170`). Before the Q-44 decision the same runner stopped at
`# verify-host: FAIL 11 props` (`results/logs/b2-verify-host.txt`, B2 Task 10).

## Clean build

The Makefile has no `clean` target. `make clean-host` runs `rm -rf build/host`, which the B2 working rules forbid.
The clean run above therefore used a fresh `git clone` of the repository, at the B2-11 commit, in a temporary
directory. The clone has no `build/` directory, and no file was copied into it. `make verify-host` ran there, timed
with `/usr/bin/time`. The documentation and log files of the B2-12 commit (this file, `docs/COVERAGE.md`,
`docs/COVERAGE_CLASSIFICATION.md`, `docs/CLAIMS.md`, `docs/STEP_A_INVENTORY.md` and the two logs) were written after
the run. No step executes them. Only the spec-trace gate (step 2) and the personal-path check (step 4) read such files,
and both were re-run on the final working tree before the commit.

## Long variants (not part of verify-host)

| Command | What it adds | Recorded runtime |
|---|---|---|
| `make fuzz-long` | Corpus replay and seeds 1..64 × 100000 under ASan+UBSan | 214.58 s (`results/logs/b2-fuzz-green.txt`, `wall=214.58s`) |
| `make props-long` | P-8, then P-0…P-9 on seeds 1..2000 | 59.14 s after B2-11 (`results/logs/b2-props-q44.txt`, `wall=59.14s`); 35.64 s before (`results/logs/b2-props-long.txt`) |
| `python3 tests/scripts/sim_sweep.py --seeds A..B` | The Q-42 healthy-rollout sweep over more seeds | not recorded beyond 1..200 |
| `build/host/sim/sim --campaign --seeds A..B --steps N --policy {full,readiness_only}` | The S-32 random campaign over any seed range | — |
| `make coverage` | Coverage with every never-executed line listed (step 12 prints only the summary) | the same as step 12 |
