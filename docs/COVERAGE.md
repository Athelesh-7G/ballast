# Ballast coverage

Purpose: "`docs/COVERAGE.md` lists per-file rates and every uncovered line with either the test to be written or why it is unreachable defensive code." (plan §9.4)

Status: populated in step B (B1 core; B2 core, parsers and simulator with the classification of every never-executed line)

## B1 portable core (`core/src`), host (E-H)

Measured by gcov (gcc 13.3, `-O0 --coverage`) over the 7 core test binaries (322 tests); command, raw per-file output and every never-executed line in `results/logs/b1-gcov.txt`. Each uncovered line is not yet classified here as "test to be written" or "unreachable defensive code"; that per-line list is B2 work.

| file | lines executed | branches taken at least once | lines never executed |
|---|---|---|---|
| `core/src/actions.c` | 93.81% of 97 | 84.44% of 45 | 6 |
| `core/src/core.c` | 98.65% of 666 | 92.52% of 481 | 9 |
| `core/src/evidence.c` | 97.78% of 180 | 90.06% of 171 | 4 |
| `core/src/invariants.c` | 98.77% of 162 | 84.80% of 250 | 2 |
| `core/src/profile.c` | 96.36% of 55 | 83.64% of 110 | 2 |
| `core/src/rollback.c` | 100.00% of 142 | 98.91% of 92 | 0 |
| `core/src/trace.c` | 97.08% of 308 | 73.20% of 153 | 9 |
| all | 98.01% of 1610 | — | 32 |

## B2 core, parsers and simulator (`core/src`, `parse/src`, `sim/src`), host (E-H)

Measured by `scripts/coverage.sh` (`make coverage`; gcc/gcov 13.3.0, `-O0 --coverage`). The counters come from every
core, parser and simulator test binary, `test_props 1..100`, the fuzz-quick inputs and the manifest differential.
Output before and after the Task 9 tests: `results/logs/b2-coverage.txt`. Branch rates are not reported in B2.

| file | lines executed | lines never executed |
|---|---|---|
| `core/src/actions.c` | 93.81% of 97 | 6 |
| `core/src/core.c` | 99.13% of 686 | 6 |
| `core/src/evidence.c` | 98.97% of 194 | 2 |
| `core/src/invariants.c` | 100.00% of 164 | 0 |
| `core/src/profile.c` | 100.00% of 59 | 0 |
| `core/src/rollback.c` | 100.00% of 142 | 0 |
| `core/src/trace.c` | 98.75% of 319 | 4 |
| `parse/src/journal.c` | 99.72% of 721 | 2 |
| `parse/src/manifest.c` | 98.70% of 385 | 5 |
| `sim/src/prng.c` | 100.00% of 29 | 0 |
| `sim/src/sim.c` | 97.56% of 1148 | 28 |
| module core | 1643 of 1661 (98.92%) | 18 |
| module parse | 1099 of 1106 (99.37%) | 7 |
| module sim | 1149 of 1177 (97.62%) | 28 |

After Q-44 (B2-11; step 12 of the clean `make verify-host` run, `results/logs/b2-verify-host-q44.txt`):

| file | lines executed | lines never executed |
|---|---|---|
| `core/src/actions.c` | 93.81% of 97 | 6 |
| `core/src/core.c` | 99.13% of 686 | 6 |
| `core/src/evidence.c` | 98.97% of 194 | 2 |
| `core/src/invariants.c` | 100.00% of 173 | 0 |
| `core/src/profile.c` | 100.00% of 59 | 0 |
| `core/src/rollback.c` | 100.00% of 142 | 0 |
| `core/src/trace.c` | 98.75% of 319 | 4 |
| `parse/src/journal.c` | 99.72% of 721 | 2 |
| `parse/src/manifest.c` | 98.70% of 385 | 5 |
| `sim/src/prng.c` | 100.00% of 29 | 0 |
| `sim/src/sim.c` | 96.70% of 1153 | 38 |
| module core | 1652 of 1670 (98.92%) | 18 |
| module parse | 1099 of 1106 (99.37%) | 7 |
| module sim | 1144 of 1182 (96.79%) | 38 |

There are 10 more sim lines than in the table above. Before B2-11 only the output of the Q-44 P-1 failures executed
them. 8 are DEFENSIVE (the invariant-FAIL trace line). 2 are MISSING-TEST, still open (`sim_err_name`,
`sim_model_name`; a proposal). Both are classified in `docs/COVERAGE_CLASSIFICATION.md` §5.

Every line never executed, including every line of the B1 list above, is classified in
`docs/COVERAGE_CLASSIFICATION.md` as UNREACHABLE-BY-CONSTRUCTION (with a one-sentence argument), DEFENSIVE (kept), or
MISSING-TEST. The 54 MISSING-TEST lines got their tests in Task 9 and are now executed. Two public inputs without a
specified result stay untested on purpose (SPEC_QUESTIONS Q-45).

## C-12 core recovery entry (`core/src/recover.c`, BI-7 evaluator), host (E-H)

Measured by `scripts/coverage.sh` (gcc/gcov 13.3.0, `-O0 --coverage`) after C-12, with the same runs as B2 plus
`test_core_recover`. Output before and after the three coverage-driven checks (`RV8_neg_capacity_e_capacity_state_unchanged`,
`BI7_neg_each_field_forged_mismatch`, the NULL-trace checks in `RV8_pos_null_arguments_e_arg`):
`results/logs/stepc-recovery-r2-coverage.txt`. Only the changed core files are listed; the others are unchanged.

| file | lines executed | lines never executed |
|---|---|---|
| `core/src/invariants.c` | 100.00% of 235 | 0 |
| `core/src/recover.c` | 98.11% of 53 | 1 |
| `core/src/trace.c` | 98.86% of 351 | 4 (the B2 lines) |
| module core | 1798 of 1817 (98.95%) | 19 |
| module parse | 1099 of 1106 (99.37%) | 7 |
| module sim | 1147 of 1183 (96.96%) | 36 |

The one new line never executed is classified in `docs/COVERAGE_CLASSIFICATION.md` §6. The three checks were written
after the code, driven by coverage (before them: `recover.c` 92.45% of 53, `invariants.c` 97.45% of 235).

## C-17 recovery in progress (Q-57 (b): `core/src/recover.c` RV-10, BI-7 evaluator, J-28 reader), host (E-H)

Measured by `scripts/coverage.sh` after the C-17 change, before and after one coverage-driven check written after the
code (`BI7_neg_in_progress_forged_reissue_mismatch`: the three RV-10 MISMATCH branches of the BI-7 evaluator were
never executed): `results/logs/stepc-q57-coverage.txt`. Only the changed files are listed.

| file | lines executed | lines never executed |
|---|---|---|
| `core/src/invariants.c` | 100.00% of 268 (before the check: 98.88%) | 0 |
| `core/src/recover.c` | 99.02% of 102 | 1 (the line classified in `docs/COVERAGE_CLASSIFICATION.md` §6, now line 137) |
| `core/src/trace.c` | 98.90% of 364 | 4 (the B2 lines) |
| `parse/src/journal.c` | 99.73% of 731 | 2 (unchanged) |
| module core | 1893 of 1912 (99.01%) | 19 |
| module parse | 1109 of 1116 (99.37%) | 7 |
