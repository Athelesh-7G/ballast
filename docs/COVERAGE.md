# Ballast coverage

Purpose: "`docs/COVERAGE.md` lists per-file rates and every uncovered line with either the test to be written or why it is unreachable defensive code." (plan §9.4)

Status: stub — populated in step B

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
