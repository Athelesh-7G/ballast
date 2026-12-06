# Ballast top-level Makefile (plan §12, §16.2 rule 8).
#   make build-host    host build of the pure A8 vehicle logic, its tests and host tools
#   make verify-host   build-host + run every host test (run before every commit)
#   make host-artifacts  E-H outputs of the A8 host tools into results/host/a8/
#   make build-qnx     cross-build the A8 processes for QNX (scripts/build-qnx.sh)
#   make build-core    B1 portable core + its tests, strict gcc flags (docs/SPEC.md; plan §5.3, §12)
#   make test-core     run the core tests; test-core-san: the same tests under ASan + UBSan
#   make check-core-purity / check-spec-trace   core purity gate and SPEC/TRACE checker, each with its own tests
#   make build-parse / test-parse / test-parse-san   B2 manifest parser and journal codec (docs/MANIFEST_FORMAT.md,
#                      docs/JOURNAL_FORMAT.md) with their tests, strict and under ASan + UBSan
#   make build-sim / test-sim / test-sim-san   B2 simulator library (sim/src, pure; docs/SIM_SPEC.md) and its tests
#   make fuzz-quick / fuzz-long   B2 seeded fuzz harness (tests/fuzz/, docs/FUZZ.md) under ASan + UBSan; fuzz-quick is
#                      part of verify-host, fuzz-long is not
CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L
HOSTDIR := build/host
VCOMMON := vehicle/common
VSRC := $(VCOMMON)/bv_params.c $(VCOMMON)/bv_model.c $(VCOMMON)/bv_shm.c $(VCOMMON)/bv_gw.c $(VCOMMON)/bv_lka.c \
        $(VCOMMON)/bv_rec.c $(VCOMMON)/bv_mode.c $(VCOMMON)/bv_tring.c $(VCOMMON)/bv_status.c vehicle/mirror_ctl/mc_logic.c vehicle/telemetry/tl_logic.c
VHDR := $(wildcard $(VCOMMON)/*.h) tests/vehicle/bvtest.h tests/vehicle/bvparams_load.h
TESTS := test_params test_model test_shm test_gw test_lka_rec_mode test_tring test_mirror test_telemetry test_status \
         test_p0 test_cp
TESTBINS := $(addprefix $(HOSTDIR)/,$(TESTS))
PARAMS := $(HOSTDIR)/a8.params

# ---- B1 portable core (docs/SPEC.md) ----
CORE_CC ?= gcc
CORE_WARN := -std=c11 -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion
CORE_CFLAGS := $(CORE_WARN) -O2
CORE_SANFLAGS := $(CORE_WARN) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
CORE_SRC := $(sort $(wildcard core/src/*.c))
CORE_HDR := core/include/ballast_core.h $(wildcard core/src/*.h)
CORE_TH := core/tests/th.c core/tests/th.h
CORE_TESTS := test_core_rows_a test_core_rows_b test_core_evidence test_core_rollback test_core_misc \
              test_core_golden test_core_invariants test_core_b2 test_core_recover
CORE_BINS := $(addprefix $(HOSTDIR)/core/,$(CORE_TESTS))
CORE_SAN_BINS := $(addprefix $(HOSTDIR)/core-san/,$(CORE_TESTS))

# ---- B2 parsers (parse/: pure C11 like the core; tests reuse core/tests/th.c) ----
PARSE_SRC := $(sort $(wildcard parse/src/*.c))
PARSE_HDR := $(wildcard parse/include/*.h) $(wildcard parse/src/*.h)
PARSE_TESTS := test_manifest test_journal
PARSE_BINS := $(addprefix $(HOSTDIR)/parse/,$(PARSE_TESTS))
PARSE_SAN_BINS := $(addprefix $(HOSTDIR)/parse-san/,$(PARSE_TESTS))
PARSE_INC := -Icore/include -Icore/tests -Iparse/include
PARSE_DEPS := $(PARSE_SRC) $(PARSE_HDR) $(CORE_SRC) $(CORE_HDR) $(CORE_TH)
# ---- B2 simulator library (sim/src: pure C11; links the parsers and the core) ----
SIM_SRC := $(sort $(wildcard sim/src/*.c))
SIM_HDR := $(wildcard sim/include/*.h) $(wildcard sim/src/*.h)
SIM_TESTS := test_prng test_sim test_sim_scenarios
SIM_BINS := $(addprefix $(HOSTDIR)/sim/,$(SIM_TESTS))
SIM_SAN_BINS := $(addprefix $(HOSTDIR)/sim-san/,$(SIM_TESTS))
SIM_INC := $(PARSE_INC) -Isim/include
SIM_DEPS := $(SIM_SRC) $(SIM_HDR) $(PARSE_DEPS)
# ---- B2 fuzz harness (tests/fuzz/: a host tool, not pure; built strict and with ASan + UBSan) ----
FUZZ_DEPS := tests/fuzz/fuzz.c $(SIM_DEPS)
FUZZ_LINK := $(SIM_SRC) $(PARSE_SRC) $(CORE_SRC)

.PHONY: build-host verify-host test-vehicle host-artifacts build-qnx clean-host build-core test-core test-core-san \
        check-core-purity check-spec-trace build-parse test-parse test-parse-san build-sim test-sim test-sim-san \
        build-fuzz fuzz-quick fuzz-long sim-manifests-check sim-determinism sim-sweep sim-golden props props-long props-p8 coverage ref-check
build-host: $(PARAMS) $(TESTBINS) $(HOSTDIR)/plant_errtab

$(HOSTDIR):
	mkdir -p $@

$(PARAMS): config/functions.json scripts/lib/a8-params.py | $(HOSTDIR)
	python3 scripts/lib/a8-params.py render config/functions.json > $@.tmp && mv $@.tmp $@

# P0 reaction-probe stub logic (PROMPT 24 E2): pure, its own sources only
$(HOSTDIR)/test_p0: tests/vehicle/test_p0.c vehicle/diag/p0_logic.c vehicle/diag/p0_logic.h tests/vehicle/bvtest.h | $(HOSTDIR)
	$(CC) $(CFLAGS) -o $@ tests/vehicle/test_p0.c vehicle/diag/p0_logic.c -lm

# containment-probe logic (PROMPT 24 E3): pure, its own sources only
$(HOSTDIR)/test_cp: tests/vehicle/test_cp.c vehicle/diag/cp_logic.c vehicle/diag/cp_logic.h tests/vehicle/bvtest.h | $(HOSTDIR)
	$(CC) $(CFLAGS) -o $@ tests/vehicle/test_cp.c vehicle/diag/cp_logic.c -lm

$(HOSTDIR)/test_%: tests/vehicle/test_%.c $(VSRC) $(VHDR) | $(HOSTDIR)
	$(CC) $(CFLAGS) -pthread -o $@ $< $(VSRC) -lm

$(HOSTDIR)/plant_errtab: vehicle/tools/plant_errtab.c $(VSRC) $(VHDR) | $(HOSTDIR)
	$(CC) $(CFLAGS) -o $@ $< $(VSRC) -lm

$(HOSTDIR)/core $(HOSTDIR)/core-san:
	mkdir -p $@

# ---- step C reference-model comparison (tests/ref/, docs/REFMODEL.md): the C trace driver over the real core ----
REF_DRV := $(HOSTDIR)/ref/refdrv
REF_SIMEXP := $(HOSTDIR)/ref/simexport
$(HOSTDIR)/ref:
	mkdir -p $@

$(REF_DRV): tests/ref/refdrv.c $(CORE_SRC) $(CORE_HDR) | $(HOSTDIR)/ref
	$(CORE_CC) $(CORE_CFLAGS) -Icore/include -o $@ tests/ref/refdrv.c $(CORE_SRC)

$(REF_SIMEXP): tests/ref/simexport.c $(SIM_DEPS) | $(HOSTDIR)/ref
	$(CORE_CC) $(CORE_CFLAGS) $(SIM_INC) -o $@ tests/ref/simexport.c $(SIM_SRC) $(PARSE_SRC) $(CORE_SRC)

# make ref-check: build every input, compare the core with the SPEC-only Python model (tests/ref/run.sh)
ref-check: $(REF_DRV) $(REF_SIMEXP)
	tests/ref/run.sh $(HOSTDIR)/ref $(REF_DRV) $(REF_SIMEXP)

$(HOSTDIR)/core/%: core/tests/%.c $(CORE_SRC) $(CORE_HDR) $(CORE_TH) | $(HOSTDIR)/core
	$(CORE_CC) $(CORE_CFLAGS) -Icore/include -Icore/tests -o $@ $< core/tests/th.c $(CORE_SRC)

$(HOSTDIR)/core-san/%: core/tests/%.c $(CORE_SRC) $(CORE_HDR) $(CORE_TH) | $(HOSTDIR)/core-san
	$(CORE_CC) $(CORE_SANFLAGS) -Icore/include -Icore/tests -o $@ $< core/tests/th.c $(CORE_SRC)

build-core: $(CORE_BINS)

$(HOSTDIR)/parse $(HOSTDIR)/parse-san:
	mkdir -p $@

$(HOSTDIR)/parse/test_%: parse/tests/test_%.c $(PARSE_DEPS) | $(HOSTDIR)/parse
	$(CORE_CC) $(CORE_CFLAGS) $(PARSE_INC) -o $@ $< core/tests/th.c $(PARSE_SRC) $(CORE_SRC)

$(HOSTDIR)/parse-san/test_%: parse/tests/test_%.c $(PARSE_DEPS) | $(HOSTDIR)/parse-san
	$(CORE_CC) $(CORE_SANFLAGS) $(PARSE_INC) -o $@ $< core/tests/th.c $(PARSE_SRC) $(CORE_SRC)

$(HOSTDIR)/parse/mfcheck: parse/tools/mfcheck.c $(PARSE_DEPS) | $(HOSTDIR)/parse
	$(CORE_CC) $(CORE_CFLAGS) $(PARSE_INC) -o $@ $< $(PARSE_SRC) $(CORE_SRC)

build-parse: $(PARSE_BINS) $(HOSTDIR)/parse/mfcheck

test-parse: build-parse
	@set -e; for t in $(PARSE_BINS); do echo "== $$t"; $$t; done; echo "test-parse: all parser tests passed"

test-parse-san: $(PARSE_SAN_BINS)
	@set -e; for t in $(PARSE_SAN_BINS); do echo "== $$t"; $$t; done; echo "test-parse-san: all parser tests passed under ASan+UBSan"

$(HOSTDIR)/sim $(HOSTDIR)/sim-san:
	mkdir -p $@

$(HOSTDIR)/sim/test_%: sim/tests/test_%.c $(SIM_DEPS) | $(HOSTDIR)/sim
	$(CORE_CC) $(CORE_CFLAGS) $(SIM_INC) -o $@ $< core/tests/th.c $(SIM_SRC) $(PARSE_SRC) $(CORE_SRC)

$(HOSTDIR)/sim-san/test_%: sim/tests/test_%.c $(SIM_DEPS) | $(HOSTDIR)/sim-san
	$(CORE_CC) $(CORE_SANFLAGS) $(SIM_INC) -o $@ $< core/tests/th.c $(SIM_SRC) $(PARSE_SRC) $(CORE_SRC)

# the simulator command line (sim/cli: a host tool with file I/O, not part of the pure library)
SIM_CLI := $(HOSTDIR)/sim/sim
SIM_CLI_SAN := $(HOSTDIR)/sim-san/sim
$(SIM_CLI): sim/cli/sim_main.c $(SIM_DEPS) | $(HOSTDIR)/sim
	$(CORE_CC) $(CORE_CFLAGS) $(SIM_INC) -o $@ sim/cli/sim_main.c $(SIM_SRC) $(PARSE_SRC) $(CORE_SRC)

$(SIM_CLI_SAN): sim/cli/sim_main.c $(SIM_DEPS) | $(HOSTDIR)/sim-san
	$(CORE_CC) $(CORE_SANFLAGS) $(SIM_INC) -o $@ sim/cli/sim_main.c $(SIM_SRC) $(PARSE_SRC) $(CORE_SRC)

build-sim: $(SIM_BINS) $(SIM_CLI) $(SIM_CLI_SAN)

test-sim: build-sim
	@set -e; for t in $(SIM_BINS); do echo "== $$t"; $$t; done; echo "test-sim: all simulator tests passed"

test-sim-san: $(SIM_SAN_BINS)
	@set -e; for t in $(SIM_SAN_BINS); do echo "== $$t"; $$t; done; echo "test-sim-san: all simulator tests passed under ASan+UBSan"

# simulator checks (PROMPT 19 Task 7, PROMPT 19-B R3): derived manifests unchanged, determinism (strict x2 + san),
# healthy-rollout sweep (Q-42; bounded: 1600 runs)
sim-manifests-check:
	scripts/make-sim-manifests.py --check

sim-determinism: build-sim
	tests/scripts/test_sim_determinism.sh

sim-sweep: build-sim
	python3 tests/scripts/sim_sweep.py --seeds 1..200

# golden traces (SIM_SPEC S-35; never written by the test) and the side-by-side script (S-36)
sim-golden: build-sim
	tests/scripts/test_sim_golden.sh
	tests/scripts/test_sim_side_by_side.sh

# property tests P-0 ... P-9 (SIM_SPEC §12; PROMPT 19 Task 8): bounded (seeds 1..100 strict, 1..20 under ASan+UBSan)
# and long (P-8 before/after hash table, then seeds 1..2000). A failure is minimised into results/logs/props-fail-*.
PROPS := $(HOSTDIR)/sim/test_props
PROPS_SAN := $(HOSTDIR)/sim-san/test_props
props: $(PROPS) $(PROPS_SAN)
	$(PROPS) 1..100
	$(PROPS_SAN) 1..20

props-p8:
	tests/scripts/props_p8_hashes.sh

props-long: $(PROPS) props-p8
	$(PROPS) 1..2000

# line coverage of core/, parse/ and sim/ by every host test (PROMPT 19 Task 9; docs/COVERAGE_CLASSIFICATION.md);
# objects in build/host/cov (ignored); prints per-file and per-module coverage and every line never executed
coverage:
	scripts/coverage.sh

$(HOSTDIR)/fuzz $(HOSTDIR)/fuzz-san:
	mkdir -p $@

$(HOSTDIR)/fuzz/fuzz: $(FUZZ_DEPS) | $(HOSTDIR)/fuzz
	$(CORE_CC) $(CORE_CFLAGS) $(SIM_INC) -o $@ tests/fuzz/fuzz.c $(FUZZ_LINK)

$(HOSTDIR)/fuzz-san/fuzz: $(FUZZ_DEPS) | $(HOSTDIR)/fuzz-san
	$(CORE_CC) $(CORE_SANFLAGS) $(SIM_INC) -o $@ tests/fuzz/fuzz.c $(FUZZ_LINK)

build-fuzz: $(HOSTDIR)/fuzz/fuzz $(HOSTDIR)/fuzz-san/fuzz

# Fixed seed sets (docs/FUZZ.md). A failing input goes to results/logs/fuzz-fail-*.hex and the run exits non-zero.
FUZZ_QUICK := --replay tests/corpus --seeds 1..4 --iters 5000
FUZZ_LONG := --replay tests/corpus --seeds 1..64 --iters 100000

fuzz-quick: build-fuzz
	tests/scripts/test_fuzz.sh $(HOSTDIR)/fuzz-san/fuzz
	$(HOSTDIR)/fuzz-san/fuzz $(FUZZ_QUICK)
	$(HOSTDIR)/fuzz/fuzz $(FUZZ_QUICK)
	@echo "fuzz-quick: harness tests, corpus replay and fixed seeds passed (strict and ASan+UBSan)"

fuzz-long: build-fuzz
	$(HOSTDIR)/fuzz-san/fuzz $(FUZZ_LONG)
	@echo "fuzz-long: corpus replay and seeds 1..64 x 100000 passed under ASan+UBSan"

test-core: build-core
	@set -e; for t in $(CORE_BINS); do echo "== $$t"; $$t; done; echo "test-core: all core tests passed"

test-core-san: $(CORE_SAN_BINS)
	@set -e; for t in $(CORE_SAN_BINS); do echo "== $$t"; $$t; done; echo "test-core-san: all core tests passed under ASan+UBSan"

check-core-purity:
	tests/scripts/test-check-core-purity.sh
	scripts/check-core-purity.sh
	scripts/check-core-purity.sh --module parse
	scripts/check-core-purity.sh --module sim

check-spec-trace:
	python3 tests/scripts/test_check_spec_trace.py
	python3 scripts/check-spec-trace.py

# the vehicle host tests (A8 harness logic) with the rendered parameters
test-vehicle: build-host
	@set -e; for t in $(TESTBINS); do echo "== $$t"; $$t $(PARAMS); done; echo "test-vehicle: all vehicle host tests passed"

# the complete host verification, 12 ordered steps, stop at the first failure (PROMPT 19 Task 10; docs/VERIFY.md);
# last line "# verify-host: PASS" or "# verify-host: FAIL <step> <name>", exit code to match
verify-host:
	@scripts/verify-host.sh

host-artifacts: build-host
	mkdir -p results/host/a8
	$(HOSTDIR)/plant_errtab $(PARAMS) > results/host/a8/plant_error_table.csv
	$(HOSTDIR)/test_model $(PARAMS) > results/host/a8/test_model_output.txt

build-qnx:
	scripts/build-qnx.sh

clean-host:
	rm -rf $(HOSTDIR)
