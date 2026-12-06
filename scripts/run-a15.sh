#!/usr/bin/env bash
# scripts/run-a15.sh: the containment probe (PROMPT 24 E3; plan 4A.7, 5.2, 7.2), a thin wrapper over the pilot runner
# scripts/run-conditions.sh (thermal gate, host-turbo checks, pin verification, INVALID-TRIAL POLICY, candidate start
# and scripted stop reused unchanged; the containment steps are its K-<op>-<abilities> conditions).
#   scripts/run-a15.sh --seed S --series planned [--plan-only | --check-only]
#       block 1, tag a15k: K-schedset-planned and K-kill-planned, reps_planned (30) each, randomized order
#   scripts/run-a15.sh --seed S --series matrix [--plan-only | --check-only]
#       block 2, tag a15k: K-<schedset|kill>-<matrix_abilities> (nopriority, noschedule, nosignal), reps_matrix (3) each;
#       the matrix row "planned" is the planned series
#   scripts/run-a15.sh --smoke COND [--seed S]      one trial of COND, tag smokek (smoke test; not result data)
# Settings: config/a15-containment.json. Exit code: that of scripts/run-conditions.sh.
# Analysis: scripts/contain-analyze.py --out-json F --out-md F results/raw/<block> ...
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
CFG=config/a15-containment.json
usage() { echo "usage: $0 --seed S --series planned|matrix [--plan-only | --check-only] | --smoke COND [--seed S]" >&2; exit 2; }
SEED="" SERIES="" SMOKE="" MODE=()
while [ $# -gt 0 ]; do
  case "$1" in
    --seed) SEED="${2:-}"; shift 2 ;;
    --series) SERIES="${2:-}"; shift 2 ;;
    --smoke) SMOKE="${2:-}"; shift 2 ;;
    --plan-only | --check-only) MODE+=("$1"); shift ;;
    *) usage ;;
  esac
done
c() { python3 -c "import json; v=json.load(open('${CFG}'))['$1']; print(','.join(v) if isinstance(v, list) else v)"; }
if [ -n "${SMOKE}" ]; then
  [[ "${SMOKE}" =~ ^K-(schedset|kill)-(planned|nopriority|noschedule|nosignal)$ ]] || { echo "error: --smoke COND must be K-<schedset|kill>-<planned|nopriority|noschedule|nosignal>" >&2; exit 2; }
  exec scripts/run-conditions.sh --seed "${SEED:-1}" --block 1 --trials-per-condition 1 --conditions "${SMOKE}" --tele on --tag smokek --no-repeat "${MODE[@]}"
fi
[ -n "${SEED}" ] || usage
case "${SERIES}" in
  planned) exec scripts/run-conditions.sh --seed "${SEED}" --block 1 --trials-per-condition "$(c reps_planned)" \
    --conditions K-schedset-planned,K-kill-planned --tele on --tag a15k "${MODE[@]}" ;;
  matrix)
    CONDS=""; for op in schedset kill; do for ab in $(c matrix_abilities | tr , ' '); do CONDS+="${CONDS:+,}K-${op}-${ab}"; done; done
    exec scripts/run-conditions.sh --seed "${SEED}" --block 2 --trials-per-condition "$(c reps_matrix)" --conditions "${CONDS}" --tele on --tag a15k "${MODE[@]}" ;;
  *) usage ;;
esac
