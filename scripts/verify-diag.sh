#!/usr/bin/env bash
# scripts/verify-diag.sh: build and run every A8b host test (hiccup logic, manifest script, calprobe verbatim copy,
# host sampler, noise analysis), every A8c host test (wake-probe logic, vCPU mapping, exact intervals, wake analysis),
# every A8d host test (tick logic, idle snapshot, floor-adjusted analysis), then the A8 host tests (make verify-host). Exit non-zero on any failure.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
mkdir -p build/host
cc -std=c11 -O2 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -o build/host/test_hiccup tests/vehicle/test_hiccup.c vehicle/diag/hc_logic.c -lm
echo "== build/host/test_hiccup"; build/host/test_hiccup
echo "== tests/scripts/test-make-raw-manifest.sh"; tests/scripts/test-make-raw-manifest.sh
echo "== tests/scripts/test-calprobe-verbatim.sh"; tests/scripts/test-calprobe-verbatim.sh
echo "== tests/scripts/test_host_sampler.py"; python3 tests/scripts/test_host_sampler.py 2> /dev/null
echo "== tests/scripts/test_analyze_noise.py"; python3 tests/scripts/test_analyze_noise.py
cc -std=c11 -O2 -Wall -Wextra -Werror -o build/host/test_wakeprobe tests/vehicle/test_wakeprobe.c vehicle/diag/wp_logic.c
echo "== build/host/test_wakeprobe"; build/host/test_wakeprobe
echo "== tests/scripts/test_vcpumap.py"; python3 tests/scripts/test_vcpumap.py
echo "== tests/scripts/test_exactci.py"; python3 tests/scripts/test_exactci.py
echo "== tests/scripts/test_analyze_wake.py"; python3 tests/scripts/test_analyze_wake.py
cc -std=c11 -O2 -Wall -Wextra -Werror -o build/host/test_tickset tests/vehicle/test_tickset.c vehicle/diag/ts_logic.c
echo "== build/host/test_tickset"; build/host/test_tickset
echo "== tests/scripts/test_host_idle_snapshot.py"; python3 tests/scripts/test_host_idle_snapshot.py
echo "== tests/scripts/test_analyze_wake_a8d.py"; python3 tests/scripts/test_analyze_wake_a8d.py
echo "== tests/scripts/test_a8e_logic.py"; python3 tests/scripts/test_a8e_logic.py
echo "== tests/scripts/test-latest-log-sigpipe.sh"; bash tests/scripts/test-latest-log-sigpipe.sh
echo "== tests/scripts/test_late_cycles.py"; python3 tests/scripts/test_late_cycles.py
echo "== tests/scripts/test_workdrift.py"; python3 tests/scripts/test_workdrift.py
echo "== tests/scripts/test_runlevel.py"; python3 tests/scripts/test_runlevel.py
echo "== scripts/test-candidates.sh (A9 candidate pure logic, host gcc)"; scripts/test-candidates.sh | tail -1
echo "== tests/scripts/test_candidate_configs.py"; python3 tests/scripts/test_candidate_configs.py | tail -1
echo "== tests/scripts/test_a9_parse.py"; python3 tests/scripts/test_a9_parse.py | tail -1
echo "== tests/scripts/test_e2e_stats.py"; python3 tests/scripts/test_e2e_stats.py | tail -1
echo "== tests/scripts/test_p0_analyze.py (A14 P0 analysis)"; python3 tests/scripts/test_p0_analyze.py | tail -1
echo "== tests/scripts/test_pidin_residents.py (A14 CPU 2 residents)"; python3 tests/scripts/test_pidin_residents.py | tail -1
echo "== tests/scripts/test_contain_analyze.py (A15 containment analysis)"; python3 tests/scripts/test_contain_analyze.py | tail -1
echo "== tests/scripts/test_host_power.py (AC-online and power-profile precondition)"; python3 tests/scripts/test_host_power.py | tail -1
echo "== tests/scripts/test-target-clean.sh (block-start cleanliness check per section)"; bash tests/scripts/test-target-clean.sh | tail -1
echo "== tests/scripts/test-runid-length.sh (run ids fit the harness rule at plan time)"; bash tests/scripts/test-runid-length.sh | tail -1
echo "== make verify-host"; make -s verify-host
echo "verify-diag: all A8b, A8c, A8d, A8e, A8f, A9 and A8 host tests passed"
