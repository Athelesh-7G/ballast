#!/usr/bin/env python3
"""Tests of scripts/lib/trial_policy.py (PROMPT 21 INVALID-TRIAL POLICY; written before the implementation).
Policy: an INVALID trial is discarded and recorded; its slot may be repeated AT MOST ONCE; the block STOPS when it has
accumulated 3 INVALID trials or when any slot is invalid twice. A valid trial advances to the next slot.
decide(history) -> ("next" | "repeat" | "stop", reason); history = list of {"slot": int, "valid": bool} in run order,
the last entry being the trial just finished. The CLI reads a JSON-lines history file and prints "<action> <reason>"."""
import importlib.util, json, os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "../../scripts/lib/trial_policy.py")
spec = importlib.util.spec_from_file_location("tp", SCRIPT)
P = importlib.util.module_from_spec(spec); spec.loader.exec_module(P)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def h(*pairs):
    return [{"slot": s, "valid": v} for s, v in pairs]


check("valid_advances", P.decide(h((1, True)))[0] == "next")
check("first_invalid_repeats", P.decide(h((1, False)))[0] == "repeat")
check("repeat_valid_advances", P.decide(h((1, False), (1, True)))[0] == "next")
a, r = P.decide(h((1, False), (1, False)))
check("slot_invalid_twice_stops", a == "stop" and "slot 1" in r and "twice" in r)
a, r = P.decide(h((1, False), (1, True), (2, False), (2, True), (3, False)))
check("third_invalid_in_block_stops", a == "stop" and "3 INVALID" in r)
check("two_invalid_other_slots_repeats", P.decide(h((1, False), (1, True), (2, False)))[0] == "repeat")
check("valid_after_two_invalid_advances", P.decide(h((1, False), (1, True), (2, False), (2, True)))[0] == "next")
a, r = P.decide(h((1, False), (1, True), (2, False), (2, False)))
check("third_invalid_same_slot_twice_stops", a == "stop")
check("many_valid_advance", P.decide(h(*[(i, True) for i in range(1, 11)]))[0] == "next")
# boundaries and refusals
for name, bad in [("empty_history_refused", []), ("slot_not_int_refused", [{"slot": "1", "valid": True}]),
                  ("valid_not_bool_refused", [{"slot": 1, "valid": 1}]),
                  ("third_attempt_refused", h((1, False), (1, False), (1, False))),
                  ("slot_goes_back_refused", h((2, True), (1, True))),
                  ("repeat_after_valid_refused", h((1, True), (1, True)))]:
    try:
        P.decide(bad); ok = False
    except ValueError:
        ok = True
    check(name, ok)
# CLI
with tempfile.TemporaryDirectory() as d:
    f = os.path.join(d, "attempts.jsonl")
    open(f, "w").write("".join(json.dumps(x) + "\n" for x in h((1, False))))
    cp = subprocess.run([sys.executable, SCRIPT, f], capture_output=True, text=True)
    check("cli_repeat", cp.returncode == 0 and cp.stdout.startswith("repeat "))
    open(f, "a").write(json.dumps({"slot": 1, "valid": False}) + "\n")
    cp = subprocess.run([sys.executable, SCRIPT, f], capture_output=True, text=True)
    check("cli_stop", cp.returncode == 0 and cp.stdout.startswith("stop "))
    open(f, "w").write("not json\n")
    cp = subprocess.run([sys.executable, SCRIPT, f], capture_output=True, text=True)
    check("cli_bad_input_exit2", cp.returncode == 2)
print(f"tests/scripts/test_trial_policy.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
