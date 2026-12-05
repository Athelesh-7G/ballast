#!/usr/bin/env bash
# scripts/lib/thermal-gate.sh: the permanent pre-trial thermal gate for every host-side timing runner (user decision
# 2026-12-06, PROMPT 20). Source it; call `tgate OUTDIR` right before each trial's start snapshot. It runs
# scripts/thermal-gate.py gate with the ONE set of values in config/a13.json thermal_gate (t_gate_c, poll_s, bound_s;
# the evidence is thermal_gate._evidence) and appends the result to OUTDIR/gate.jsonl.
# Returns 0 when the package is <= T_gate; on a bound overrun it prints "ABORT BLOCK ..." with the lowest temperature
# and the evidence and returns 8: the caller must abort the whole block (never raise T_gate, never skip the gate).
TG_REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
tgate() {
  local out="$1" v rc
  v="$(python3 -c "import json; g=json.load(open('${TG_REPO}/config/a13.json'))['thermal_gate']; print(g['t_gate_c'], g['poll_s'], g['bound_s'])")" || return 1
  set -- ${v} "${out}"
  python3 "${TG_REPO}/scripts/thermal-gate.py" gate --t-gate-c "$1" --poll-s "$2" --bound-s "$3" --out "$4/gate.jsonl"; rc=$?
  if [ "${rc}" = 4 ]; then
    echo "ABORT BLOCK: package temperature did not reach T_gate $1 C within $3 s; lowest seen $(python3 -c 'import json,sys; print(json.loads(open(sys.argv[1]).read().splitlines()[-1])["lowest_c"])' "$4/gate.jsonl") C; evidence: $(python3 -c "import json; print(json.load(open('${TG_REPO}/config/a13.json'))['thermal_gate']['_evidence'])")"
    return 8
  fi
  return "${rc}"
}
