# Ballast top-level Makefile (plan §12, §16.2 rule 8).
#   make build-host    host build of the pure A8 vehicle logic, its tests and host tools
#   make verify-host   build-host + run every host test (run before every commit)
#   make host-artifacts  E-H outputs of the A8 host tools into results/host/a8/
#   make build-qnx     cross-build the A8 processes for QNX (scripts/build-qnx.sh)
CC ?= cc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L
HOSTDIR := build/host
VCOMMON := vehicle/common
VSRC := $(VCOMMON)/bv_params.c $(VCOMMON)/bv_model.c $(VCOMMON)/bv_shm.c $(VCOMMON)/bv_gw.c $(VCOMMON)/bv_lka.c \
        $(VCOMMON)/bv_rec.c $(VCOMMON)/bv_mode.c $(VCOMMON)/bv_tring.c $(VCOMMON)/bv_status.c vehicle/mirror_ctl/mc_logic.c vehicle/telemetry/tl_logic.c
VHDR := $(wildcard $(VCOMMON)/*.h) tests/vehicle/bvtest.h tests/vehicle/bvparams_load.h
TESTS := test_params test_model test_shm test_gw test_lka_rec_mode test_tring test_mirror test_telemetry test_status
TESTBINS := $(addprefix $(HOSTDIR)/,$(TESTS))
PARAMS := $(HOSTDIR)/a8.params

.PHONY: build-host verify-host host-artifacts build-qnx clean-host
build-host: $(PARAMS) $(TESTBINS) $(HOSTDIR)/plant_errtab

$(HOSTDIR):
	mkdir -p $@

$(PARAMS): config/functions.json scripts/lib/a8-params.py | $(HOSTDIR)
	python3 scripts/lib/a8-params.py render config/functions.json > $@.tmp && mv $@.tmp $@

$(HOSTDIR)/test_%: tests/vehicle/test_%.c $(VSRC) $(VHDR) | $(HOSTDIR)
	$(CC) $(CFLAGS) -pthread -o $@ $< $(VSRC) -lm

$(HOSTDIR)/plant_errtab: vehicle/tools/plant_errtab.c $(VSRC) $(VHDR) | $(HOSTDIR)
	$(CC) $(CFLAGS) -o $@ $< $(VSRC) -lm

verify-host: build-host
	@set -e; for t in $(TESTBINS); do echo "== $$t"; $$t $(PARAMS); done; echo "verify-host: all host tests passed"

host-artifacts: build-host
	mkdir -p results/host/a8
	$(HOSTDIR)/plant_errtab $(PARAMS) > results/host/a8/plant_error_table.csv
	$(HOSTDIR)/test_model $(PARAMS) > results/host/a8/test_model_output.txt

build-qnx:
	scripts/build-qnx.sh

clean-host:
	rm -rf $(HOSTDIR)
