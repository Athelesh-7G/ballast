#!/usr/bin/env bash
# scripts/lib/keephot.sh: host wrapper for the A8e keep-hot idle spinners (scripts/target/keephot.sh on the target).
# Sourced by scripts/run-a8e.sh, or run directly:
#   scripts/lib/keephot.sh check | clean       list / kill -9 spinhot processes on the target
#   scripts/lib/keephot.sh selftest OUTDIR     tool test (not a dataset): hold on CPUs 1 2 3 for <= 30 s, readback,
#                                              refusal of CPU 0, stop, pidin verification; output in OUTDIR/
# Functions (callers set KH_DIR, the raw directory of the run, before kh_start):
#   kh_install BUILD_DIR      copy spinhot + keephot.sh to /tmp/ballast_a8e and verify spinhot by sha256
#   kh_start RUN PRIO MAXS CPU...   start the holder ssh session in the background; wait (bounded 30 s) for
#                                   "keephot ready"; return 0 only if the readback said OK
#   kh_readback RUN PRIO      pidin readback of the spinners (appends to KH_DIR/keephot-readback.txt)
#   kh_stop RUN               SIGTERM + pidin verification on the target, then wait (bounded) for the holder
# Guest CPU 0 is refused on the target side; the spinners also stop by themselves after MAXS s.
KH_REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
KH_T="${KH_REPO}/scripts/target.sh"
KH_TD=/tmp/ballast_a8e
KH_PID=""

kh_ssh() { local s="$1"; shift; timeout "${s}" "${KH_T}" ssh root "$@"; }

kh_install() {
  local b="$1" h
  kh_ssh 60 "mkdir -p ${KH_TD}" || return 1
  timeout 60 "${KH_T}" put root "${b}/spinhot" "${KH_TD}/spinhot" || return 1
  timeout 60 "${KH_T}" put root "${KH_REPO}/scripts/target/keephot.sh" "${KH_TD}/keephot.sh" || return 1
  kh_ssh 30 "chmod 755 ${KH_TD}/spinhot" || return 1
  h="$(sha256sum "${b}/spinhot" | cut -d' ' -f1)"
  kh_ssh 60 "openssl dgst -sha256 ${KH_TD}/spinhot" | grep -aq "= ${h}" || { echo "kh_install: target spinhot differs" >&2; return 1; }
  echo "${h}"
}

kh_start() {
  local run="$1" prio="$2" maxs="$3"; shift 3
  : > "${KH_DIR}/keephot-hold.txt"
  timeout "$((maxs + 60))" "${KH_T}" ssh root "sh ${KH_TD}/keephot.sh hold ${run} ${prio} ${maxs} $*" >> "${KH_DIR}/keephot-hold.txt" 2>&1 < /dev/null &
  KH_PID=$!
  local i
  for i in $(seq 1 60); do
    grep -q "keephot ready" "${KH_DIR}/keephot-hold.txt" && break
    kill -0 "${KH_PID}" 2> /dev/null || break
    sleep 0.5
  done
  grep -q "keephot ready" "${KH_DIR}/keephot-hold.txt" || { echo "kh_start: spinners not ready" >&2; return 1; }
  grep -q "keephot readback OK" "${KH_DIR}/keephot-hold.txt"
}

kh_readback() {
  { echo "# readback $(date -Iseconds)"; kh_ssh 60 "sh ${KH_TD}/keephot.sh readback $1 $2"; } >> "${KH_DIR}/keephot-readback.txt" 2>&1
  tail -1 "${KH_DIR}/keephot-readback.txt" | grep -q "keephot readback OK"
}

kh_stop() {
  local rc=0 i
  kh_ssh 60 "sh ${KH_TD}/keephot.sh stop $1" >> "${KH_DIR}/keephot-stop.txt" 2>&1 || rc=1
  if [ -n "${KH_PID}" ]; then
    for i in $(seq 1 60); do kill -0 "${KH_PID}" 2> /dev/null || break; sleep 0.5; done
    if kill -0 "${KH_PID}" 2> /dev/null; then kill -TERM "${KH_PID}" 2> /dev/null; rc=1; echo "kh_stop: holder session did not end" >> "${KH_DIR}/keephot-stop.txt"; fi
    wait "${KH_PID}" 2> /dev/null || true
    KH_PID=""
  fi
  grep -q "keephot hold done" "${KH_DIR}/keephot-hold.txt" || rc=1
  grep -q "keephot stop: pidin shows no spinhot" "${KH_DIR}/keephot-stop.txt" || rc=1
  return "${rc}"
}

if [ "${BASH_SOURCE[0]}" = "$0" ]; then
  set -u
  case "${1:-}" in
    check | clean)
      kh_ssh 60 "mkdir -p ${KH_TD}"; timeout 60 "${KH_T}" put root "${KH_REPO}/scripts/target/keephot.sh" "${KH_TD}/keephot.sh"
      exec timeout 60 "${KH_T}" ssh root "sh ${KH_TD}/keephot.sh $1" ;;
    selftest)
      [ $# -eq 2 ] || { echo "usage: $0 selftest OUTDIR" >&2; exit 2; }
      KH_DIR="$2"; mkdir -p "${KH_DIR}"
      echo "# keephot selftest $(date -Iseconds) (tool test, not a dataset)" > "${KH_DIR}/selftest.txt"
      echo "spinhot sha256 $(kh_install "${KH_REPO}/build/a8e")" >> "${KH_DIR}/selftest.txt"
      echo "--- refusal of CPU 0:" >> "${KH_DIR}/selftest.txt"
      kh_ssh 30 "sh ${KH_TD}/keephot.sh hold selftest0 1 5 0 1; echo exit=\$?" >> "${KH_DIR}/selftest.txt" 2>&1
      kh_ssh 30 "sh ${KH_TD}/keephot.sh check" >> "${KH_DIR}/selftest.txt" 2>&1
      echo "--- hold on CPUs 1 2 3, FIFO 1, max 30 s:" >> "${KH_DIR}/selftest.txt"
      if kh_start selftest 1 30 1 2 3; then echo "kh_start: OK" >> "${KH_DIR}/selftest.txt"; else echo "kh_start: FAILED" >> "${KH_DIR}/selftest.txt"; fi
      echo "--- second start while running (must be refused):" >> "${KH_DIR}/selftest.txt"
      kh_ssh 30 "sh ${KH_TD}/keephot.sh hold selftest2 1 5 2; echo exit=\$?" >> "${KH_DIR}/selftest.txt" 2>&1
      sleep 3
      if kh_readback selftest 1; then echo "kh_readback: OK" >> "${KH_DIR}/selftest.txt"; else echo "kh_readback: FAILED" >> "${KH_DIR}/selftest.txt"; fi
      if kh_stop selftest; then echo "kh_stop: OK" >> "${KH_DIR}/selftest.txt"; else echo "kh_stop: FAILED" >> "${KH_DIR}/selftest.txt"; fi
      for f in keephot-hold.txt keephot-readback.txt keephot-stop.txt; do echo "--- ${f}" >> "${KH_DIR}/selftest.txt"; cat "${KH_DIR}/${f}" >> "${KH_DIR}/selftest.txt"; done
      echo "--- check after:" >> "${KH_DIR}/selftest.txt"; kh_ssh 30 "sh ${KH_TD}/keephot.sh check" >> "${KH_DIR}/selftest.txt" 2>&1
      cat "${KH_DIR}/selftest.txt" ;;
    *) echo "usage: $0 check | clean | selftest OUTDIR   (or source it)" >&2; exit 2 ;;
  esac
fi
