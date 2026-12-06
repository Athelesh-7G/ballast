#!/usr/bin/env bash
# Smoke test (PROMPT 24 matrix stop): every run id scripts/run-conditions.sh can build must pass the harness rule
# bv_run_id_valid (vehicle/common/bv_rec.c: 1..40 chars of [A-Za-z0-9_-]); K-schedset-noschedule/-nopriority built
# 41-char ids and every harness process exited 2 (usage). Checked at plan time (--plan-only), for the largest slot
# number a block can reach (UNINFORMATIVE repeats can double the slots). Written before the fix.
set -u
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
n=0 f=0
t() { n=$((n + 1)); local want="$1" name="$2"; shift 2; local got; scripts/run-conditions.sh "$@" > /dev/null 2>&1; got=$?
  if [ "${got}" = "${want}" ]; then echo "ok   ${name}"; else echo "FAIL ${name} (exit ${got}, want ${want})"; f=$((f + 1)); fi; }
M=K-schedset-nopriority,K-schedset-noschedule,K-schedset-nosignal,K-kill-nopriority,K-kill-noschedule,K-kill-nosignal
t 0 matrix_ids_fit --seed 241207 --block 2 --trials-per-condition 3 --conditions "${M}" --tele on --tag a15k --plan-only
t 0 planned_ids_fit --seed 241207 --block 1 --trials-per-condition 30 --conditions K-schedset-planned,K-kill-planned --tele on --tag a15k --plan-only
t 0 p0_ids_fit --seed 241206 --block 1 --trials-per-condition 6 --conditions P0-C0,P0-rc2-cpu1,P0-rc2-cpu2 --tag a14p0 --plan-only
# a valid 8-char tag with 3-digit slot numbers: a15kxxxxb1t120-K-schedset-planned-on-HHMMSS = 43 chars
t 2 over_40_refused_at_plan_time --seed 1 --block 1 --trials-per-condition 60 --conditions K-schedset-planned --tele on --tag a15kxxxx --plan-only
t 2 bad_char_tag_refused --seed 1 --block 1 --trials-per-condition 1 --conditions C0 --tag 'a.b' --plan-only
out="$(scripts/run-conditions.sh --seed 241207 --block 2 --trials-per-condition 3 --conditions "${M}" --tele on --tag a15k --plan-only 2>&1)"
n=$((n + 1)); if grep -q "run-id form" <<< "${out}" && grep -q "K-schedset-nosched" <<< "${out}"; then echo "ok   plan_prints_run_id_form"; else echo "FAIL plan_prints_run_id_form"; f=$((f + 1)); fi
echo "tests/scripts/test-runid-length.sh: ${n} checks, ${f} failed"
[ "${f}" = 0 ]
