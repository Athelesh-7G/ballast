#!/usr/bin/env bash
# scripts/test-candidates.sh: host unit tests of the candidate pure logic (A9 Task 7), plain gcc, no QNX.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${REPO}/build/host-candidates"; mkdir -p "${OUT}"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -o "${OUT}/test_ta_logic" "${REPO}/tests/candidates/test_ta_logic.c" "${REPO}/workloads/telematics-agent/ta_logic.c"
"${OUT}/test_ta_logic"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -o "${OUT}/test_ta_a11" "${REPO}/tests/candidates/test_ta_a11.c" "${REPO}/workloads/telematics-agent/ta_logic.c"
"${OUT}/test_ta_a11"
# A11: reference v1/v2 cache files from the documented formats (compared by SHA-256 against target files)
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -o "${OUT}/ta_cachegen" "${REPO}/workloads/telematics-agent/tools/ta_cachegen.c" "${REPO}/workloads/telematics-agent/ta_logic.c"
"${OUT}/ta_cachegen" "${OUT}/ref-v1-cache.dat" "${OUT}/ref-v2-cache.dat"
(cd "${OUT}" && sha256sum ref-v1-cache.dat ref-v2-cache.dat)
