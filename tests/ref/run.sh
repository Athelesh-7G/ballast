#!/usr/bin/env bash
# tests/ref/run.sh: the step C reference-model comparison (docs/REFMODEL.md), run by `make ref-check`.
#   tests/ref/run.sh OUTDIR DRIVER SIMEXPORT
# Builds every input sequence (the SPEC examples, the simulator scenarios and seeded campaigns, the fuzz-corpus
# manifests the real parser accepts, the bounded explorer, and (C-13) the recovery sequences of every journal prefix:
# journal corpus, every simulator scenario and campaign run, every explorer branch, and every prefix of the journals
# the recovery runs wrote, a second crash), self-tests the harness, then compares the core (DRIVER) with the Python
# model (tests/ref/compare.py). Stops at the first failed step; outputs stay in OUTDIR (never deleted). Exit 0 = PASS.
set -euo pipefail
[ $# -eq 3 ] || { sed -n '2,6p' "$0"; exit 2; }
out=$1 drv=$2 simexp=$3
mkdir -p "${out}"
echo "# ref: inputs"
python3 tests/ref/spec_examples.py
python3 tests/ref/spec_examples.py --write-events "${out}/spec.events"
"${simexp}" scenarios 1 2 "${out}/sc.events" "${out}/sc.expect" "${out}/rec-sc.events"
"${simexp}" campaign 1 40 0 "${out}/cp0.events" "${out}/cp0.expect" "${out}/rec-cp0.events"
"${simexp}" campaign 1 40 1 "${out}/cp1.events" "${out}/cp1.expect" "${out}/rec-cp1.events"
"${simexp}" journal tests/corpus/journal/*.hex > "${out}/rec-corpus.events"
"${simexp}" manifest tests/corpus/manifest/*.hex > "${out}/corpus-start.txt"
echo "corpus: $(grep -c '^EV ' "${out}/corpus-start.txt") accepted, $(grep -c '^# ' "${out}/corpus-start.txt") refused by the parser (never reach the core)"
python3 tests/ref/drive.py corpus "${out}/corpus-start.txt" "${out}/corpus.events"
python3 tests/ref/explore.py "${out}/explore.events"
echo "# ref: the driver reproduces the simulator's own core lines"
for s in sc cp0 cp1; do
    "${drv}" "${out}/${s}.events" 2>/dev/null > "${out}/${s}.trace"
    grep -v '^B11 ' "${out}/${s}.trace" | cmp - "${out}/${s}.expect"
    echo "${s}: driver output identical to the simulator trace"
done
echo "# ref: recovery inputs from core traces (C-13), cross-checked against the journal reader on the simulator runs"
for s in sc cp0 cp1; do
    python3 tests/ref/recprefix.py --check "${out}/rec-${s}.events" "${out}/${s}.events" "${out}/${s}.trace"
done
"${drv}" "${out}/explore.events" 2>/dev/null > "${out}/explore.trace"
python3 tests/ref/recprefix.py "${out}/explore.events" "${out}/explore.trace" "${out}/rec-explore.events"
for s in corpus sc cp0 cp1 explore; do  # the second crash: every prefix of the journal each recovery run wrote
    "${drv}" "${out}/rec-${s}.events" 2>/dev/null > "${out}/rec-${s}.trace"
    python3 tests/ref/recprefix.py "${out}/rec-${s}.events" "${out}/rec-${s}.trace" "${out}/rec2-${s}.events"
done
echo "# ref: harness self-test"
python3 tests/ref/test_compare.py "${out}/selftest"
echo "# ref: core vs model"
python3 tests/ref/compare.py "${drv}" "${out}" "${out}/spec.events" "${out}/sc.events" "${out}/cp0.events" \
    "${out}/cp1.events" "${out}/corpus.events" "${out}/explore.events" \
    "${out}"/rec-{corpus,sc,cp0,cp1,explore}.events "${out}"/rec2-{corpus,sc,cp0,cp1,explore}.events
