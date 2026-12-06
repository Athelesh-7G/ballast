#!/usr/bin/env bash
# tests/ref/run.sh: the step C reference-model comparison (docs/REFMODEL.md), run by `make ref-check`.
#   tests/ref/run.sh OUTDIR DRIVER SIMEXPORT
# Builds every input sequence (the SPEC examples, the simulator scenarios and seeded campaigns, the fuzz-corpus
# manifests the real parser accepts, the bounded explorer), self-tests the harness, then compares the core (DRIVER)
# with the Python model (tests/ref/compare.py). Stops at the first failed step; outputs stay in OUTDIR (never deleted). Exit 0 = PASS.
set -euo pipefail
[ $# -eq 3 ] || { sed -n '2,6p' "$0"; exit 2; }
out=$1 drv=$2 simexp=$3
mkdir -p "${out}"
echo "# ref: inputs"
python3 tests/ref/spec_examples.py
python3 tests/ref/spec_examples.py --write-events "${out}/spec.events"
"${simexp}" scenarios 1 2 "${out}/sc.events" "${out}/sc.expect"
"${simexp}" campaign 1 40 0 "${out}/cp0.events" "${out}/cp0.expect"
"${simexp}" campaign 1 40 1 "${out}/cp1.events" "${out}/cp1.expect"
"${simexp}" manifest tests/corpus/manifest/*.hex > "${out}/corpus-start.txt"
echo "corpus: $(grep -c '^EV ' "${out}/corpus-start.txt") accepted, $(grep -c '^# ' "${out}/corpus-start.txt") refused by the parser (never reach the core)"
python3 tests/ref/drive.py corpus "${out}/corpus-start.txt" "${out}/corpus.events"
python3 tests/ref/explore.py "${out}/explore.events"
echo "# ref: the driver reproduces the simulator's own core lines"
for s in sc cp0 cp1; do
    "${drv}" "${out}/${s}.events" 2>/dev/null | grep -v '^B11 ' | cmp - "${out}/${s}.expect"
    echo "${s}: driver output identical to the simulator trace"
done
echo "# ref: harness self-test"
python3 tests/ref/test_compare.py "${out}/selftest"
echo "# ref: core vs model"
python3 tests/ref/compare.py "${drv}" "${out}" "${out}/spec.events" "${out}/sc.events" "${out}/cp0.events" \
    "${out}/cp1.events" "${out}/corpus.events" "${out}/explore.events"
