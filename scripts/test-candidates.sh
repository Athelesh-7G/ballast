#!/usr/bin/env bash
# scripts/test-candidates.sh: host unit tests of the candidate pure logic (A9 Task 7), plain gcc, no QNX.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${REPO}/build/host-candidates"; mkdir -p "${OUT}"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -o "${OUT}/test_ta_logic" "${REPO}/tests/candidates/test_ta_logic.c" "${REPO}/workloads/telematics-agent/ta_logic.c"
"${OUT}/test_ta_logic"
