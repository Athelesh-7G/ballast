# FUZZ.md: seeded fuzzing of the manifest parser and the journal reader (B2 Task 6)

Evidence class of everything here: **E-H** (host build, gcc with ASan + UBSan). No QNX run is involved.
Plan basis: `PROJECT_PLAN.md` §9 (verification architecture) row L1 ("manifest and journal parsers fuzzed (no crash, no overrun, never accept
bad CRC)"); rules: `docs/MANIFEST_FORMAT.md` (M-1 … M-23), `docs/JOURNAL_FORMAT.md` (J-1 … J-29).
Results are in `results/logs/b2-fuzz-green.txt` and `results/logs/b2-manifest-diff-part2.txt`; this document holds
no measured numbers.

## 1. Files

| Path | Role |
|---|---|
| `tests/fuzz/fuzz.c` | the harness: a host tool (POSIX, `malloc`, stdio); not one of the pure modules |
| `sim/include/sim_prng.h`, `sim/src/prng.c` | the only source of randomness: the simulator PRNG of `docs/SIM_SPEC.md` S-2 / S-3 |
| `sim/tests/test_prng.c`, `tests/scripts/prng_kat.py` | PRNG known-answer tests against an independent Python implementation |
| `tests/scripts/test_fuzz.sh` | tests of the harness itself (failure file, crash path, determinism, usage, corpus guard) |
| `tests/corpus/manifest/*.hex`, `tests/corpus/journal/*.hex` | the checked-in regression corpus (§5) |

**Corpus location (decision).** The prompt names `corpus/manifest/` and `corpus/journal/` and asks to follow the
repo's test-data convention. Test inputs live under `tests/` (`tests/candidates/`, `tests/vehicle/`), so the corpus is
`tests/corpus/manifest/` and `tests/corpus/journal/`. [ASSUMPTION] a top-level `corpus/` would be the only other
reading; it would be the only test-data directory outside `tests/`.

## 2. Determinism

For seed `s`, `sim_rng_streams(s)` gives the S-3 component streams; the manifest target draws only from stream 0 and
the journal target only from stream 1, so the two targets do not shift each other. Iteration `i` of seed `s` is the
same input on every host and every build (strict or sanitized): the run summary ends in an FNV-1a digest of every
outcome, and `make fuzz-quick` runs the same seed set on both builds (the digests are expected equal; see the green
log). `tests/scripts/test_fuzz.sh` checks equal summaries for equal arguments and a different one for another seed.

## 3. Inputs and mutations

Each iteration takes one seed input, applies 1 … 4 mutations, and (journal only, half the time) repairs every
record's CRC and, half of those times, the CRC chain too, so that mutations reach the rules behind the CRC
(sequence, txid, record id, time, enumerations). Inputs are capped at 8192 bytes (`BUF_MAX`, twice M-3's limit).

**Manifest seeds:** the templates of `config/manifests/` (sorted by name).
**Manifest mutations:** bit flip; byte set; insert random bytes; delete a range; truncate; splice with a template;
deep nesting (1 … 40 levels of arrays or objects in place of a value); huge or malformed numbers; invalid UTF-8;
NUL bytes; duplicate a key/value pair; grow toward a size limit (a string to `MF_STR_MAX` ± 2, an array by
1 … `MF_ARRAY_MAX` + 1 elements, the input to `MF_INPUT_MAX` ± 2); copy a chunk within the input.

**Journal seeds** (built with the writer of `parse/`, so they are valid by construction): a rolled-back transaction
(nfn 1); a readiness_only transaction (nfn 4) that commits, then a rejection after a reboot; an nfn 0 rejection; a
header alone; the first one torn by a few bytes.
**Journal mutations:** bit flip; byte set; insert; delete; truncate; splice two journals; NUL bytes; an extreme value
in a 1-, 2-, 4- or 8-byte field; duplicate a record-sized chunk (a repeated record or a second header); swap two bytes.

## 4. Oracles

Every input runs from a heap copy of exactly its length, so ASan reports any read past it. Common to both targets:
no crash, no sanitizer report, and each input finishes within `--time-limit-ms` (default 1000 ms) [ASSUMPTION: a
generous bound that only catches hangs; the slowest input of every run is printed to stderr].

**Manifest** (`mf_parse`): result code inside the enumeration; parsing twice gives the same code, offset and bytes;
on error the offset is ≤ the input length and the output is zeroed; on accept, `mf_recheck` passes (the accepted
manifest re-validates, M-23) and independent checks hold: every string is printable ASCII and
NUL-terminated, every value sits inside the plan limits (priority, run_as, mode mask, CPU mask, port, path, recheck
count).

**Journal** (`j_reader_*`, `j_recovery_input`, `j_q39_default`): the walk ends; returned records are contiguous and
inside the buffer; **no returned record has a bad CRC** (checked with an independent table-driven CRC-32C,
self-tested on "123456789" at start-up); no returned record breaks the chain, sequence or header rules; every returned
record re-encodes byte for byte; the final status and tail agree with the walk; the reader's work counter stays
within the J-19 bound; the trusted prefix alone reads CLEAN with the same records; appending one record after the
prefix (J-24 resume) reads CLEAN with one record more; the recovery input is the same twice and agrees with the
walk; the Q-39 default never acts on a terminal or empty journal.

## 5. Failures and the corpus

A failing input is written to `<fail-dir>/fuzz-fail-<target>-s<seed>-i<iter>.hex` (default fail-dir
`results/logs/`): a `# ballast fuzz failure` line, a `# target=… seed=… iter=… oracle=…` line, then hex. The harness exits 1 for an
oracle failure, 128 + the signal number for a crash (a sanitizer report ends in SIGABRT), 2 for a usage error. The
signal handler exits instead of re-raising, so a crash leaves no core file or crash report. Replay a failure by
putting the file into a `manifest/` or `journal/` sub-directory and running `fuzz --replay <dir>`. A failure found while
replaying a corpus is named with seed 0 and the file's index (in name order) as the iteration.

The corpus keeps, per outcome class (manifest: the result code; journal: the final status and error), the shortest
input seen, within a 100000-byte budget of hex text. It is regenerated only on purpose, into an empty directory
(`--corpus-out` refuses a non-empty one):

    build/host/fuzz-san/fuzz --seeds 1..8 --iters 20000 --corpus-out <empty dir>

then reviewed and moved into `tests/corpus/`. Every corpus file is replayed by `make fuzz-quick` and fed to the
differential (`scripts/manifest-differential.py --extra-corpus tests/corpus/manifest`). `MF_E_ID` (from
`mf_to_core`) and `MF_E_ARG` (NULL argument) are not parse outcomes of a byte string and have no corpus file; they
are covered by `parse/tests/test_manifest.c`.

## 6. Running

| Target | What | In `verify-host` |
|---|---|---|
| `make fuzz-quick` | `test_fuzz.sh`; corpus replay + seeds 1..4 × 5000 iterations per target, on the ASan/UBSan build and the strict build | yes |
| `make fuzz-long` | corpus replay + seeds 1..64 × 100000 iterations per target, ASan/UBSan build | no |

Options: `fuzz --help` prints the usage line; the header comment of `tests/fuzz/fuzz.c` explains each option.

## 7. Limits

- Not coverage-guided: a seeded mutation fuzzer over hand-chosen seeds and mutations. Branches it does not reach are
  found by the gcov pass of Task 9, not here.
- The oracles, the parser and the reader have the same author; the independent pieces are the CRC-32C table, the
  Python differential (manifest) and the plan-limit checks.
- Host only: no file, `write()` or `fsync()` is fuzzed; journal durability on `/data` is step D.
