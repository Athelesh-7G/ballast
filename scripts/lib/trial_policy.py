#!/usr/bin/env python3
"""scripts/lib/trial_policy.py: the INVALID-TRIAL POLICY of the timing runners (PROMPT 21, user rule).
An INVALID trial (throttle counter increased, pinning lost, harness error, ...) is discarded and recorded with its
evidence; its slot may be repeated AT MOST ONCE; the block STOPS when it has accumulated 3 INVALID trials or when any
slot is invalid twice. The throttle rule itself is never relaxed here: this module only decides what happens next.

  decide(history) -> (action, reason), action in {"next", "repeat", "stop"}
      history: list of {"slot": int, "valid": bool} in run order; the last entry is the trial just finished.
      Raises ValueError on an inconsistent history (empty, wrong types, a slot going back, a third attempt, or a
      repeat after a valid attempt).
  CLI: trial_policy.py ATTEMPTS.jsonl  -> prints "<action> <reason>", exit 0; exit 2 on bad input.
Pure: no clock, no I/O except the CLI wrapper."""
import json, sys

MAX_ATTEMPTS_PER_SLOT = 2
MAX_INVALID_PER_BLOCK = 3


def _validate(history):
    if not history:
        raise ValueError("empty history")
    seen = {}
    last_slot = None
    for i, e in enumerate(history):
        s, v = e.get("slot"), e.get("valid")
        if not isinstance(s, int) or isinstance(s, bool) or not isinstance(v, bool):
            raise ValueError(f"entry {i}: slot must be int and valid bool: {e!r}")
        if last_slot is not None and s < last_slot:
            raise ValueError(f"entry {i}: slot {s} goes back (after {last_slot})")
        prev = seen.setdefault(s, [])
        if prev and prev[-1]:
            raise ValueError(f"entry {i}: slot {s} repeated after a valid attempt")
        prev.append(v)
        if len(prev) > MAX_ATTEMPTS_PER_SLOT:
            raise ValueError(f"entry {i}: slot {s} attempt {len(prev)} > {MAX_ATTEMPTS_PER_SLOT}")
        last_slot = s
    return seen


def decide(history):
    seen = _validate(history)
    cur = history[-1]
    if cur["valid"]:
        return "next", f"slot {cur['slot']} valid"
    n_invalid = sum(1 for e in history if not e["valid"])
    if n_invalid >= MAX_INVALID_PER_BLOCK:
        return "stop", f"block has {n_invalid} INVALID trials (limit {MAX_INVALID_PER_BLOCK}: 3 INVALID trials stop the block)"
    if len(seen[cur["slot"]]) >= MAX_ATTEMPTS_PER_SLOT:
        return "stop", f"slot {cur['slot']} invalid twice"
    return "repeat", f"slot {cur['slot']} invalid once; repeated once ({n_invalid} INVALID in the block so far)"


def main(argv):
    if len(argv) != 1:
        print("usage: trial_policy.py ATTEMPTS.jsonl", file=sys.stderr)
        return 2
    try:
        hist = [json.loads(l) for l in open(argv[0]) if l.strip()]
        a, r = decide(hist)
    except (OSError, ValueError) as e:
        print(f"trial_policy: {e}", file=sys.stderr)
        return 2
    print(f"{a} {r}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
