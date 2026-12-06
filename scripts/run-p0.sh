#!/usr/bin/env bash
# scripts/run-p0.sh: the P0 reaction-probe pilot (PROMPT 24 E2; plan 5.2, 13 A), a thin wrapper over the pilot runner
# scripts/run-conditions.sh (its thermal gate, host-turbo checks, pin verification, INVALID-TRIAL POLICY, candidate
# start/readback and scripted stop are reused unchanged; nothing is re-implemented here).
#   scripts/run-p0.sh --seed S [--plan-only | --check-only]
#       one block (block 1), tag a14p0: the conditions and trials per condition of config/a14-p0.json (P0-C0,
#       P0-rc2-cpu1, P0-rc2-cpu2; 6 each), telemetry from config/a14-p0.json, order random.Random("S:1").shuffle
#   scripts/run-p0.sh --smoke COND [--seed S]
#       one trial of COND, tag smokep0 (smoke test of the runner; not pilot data)
# Exit code: that of scripts/run-conditions.sh. Analysis: scripts/p0-analyze.py --out-json F --out-md F results/raw/<block>.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
CFG=config/a14-p0.json
usage() { echo "usage: $0 --seed S [--plan-only | --check-only] | --smoke COND [--seed S]" >&2; exit 2; }
SEED="" SMOKE="" MODE=()
while [ $# -gt 0 ]; do
  case "$1" in
    --seed) SEED="${2:-}"; shift 2 ;;
    --smoke) SMOKE="${2:-}"; shift 2 ;;
    --plan-only | --check-only) MODE+=("$1"); shift ;;
    *) usage ;;
  esac
done
c() { python3 -c "import json; v=json.load(open('${CFG}'))['$1']; print(','.join(v) if isinstance(v, list) else v)"; }
CONDS="$(c conditions)" NPER="$(c trials_per_condition)" TELE="$(c telemetry)"
if [ -n "${SMOKE}" ]; then
  [[ ",${CONDS}," == *",${SMOKE},"* ]] || { echo "error: --smoke COND must be one of ${CONDS}" >&2; exit 2; }
  exec scripts/run-conditions.sh --seed "${SEED:-1}" --block 1 --trials-per-condition 1 --conditions "${SMOKE}" --tele "${TELE}" --tag smokep0 --no-repeat "${MODE[@]}"
fi
[ -n "${SEED}" ] || usage
exec scripts/run-conditions.sh --seed "${SEED}" --block 1 --trials-per-condition "${NPER}" --conditions "${CONDS}" --tele "${TELE}" --tag a14p0 "${MODE[@]}"
