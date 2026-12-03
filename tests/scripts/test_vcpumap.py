#!/usr/bin/env python3
"""Tests of scripts/lib/vcpumap.py (A8c Task 4): vCPU-thread identification from schedstat run_time deltas."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("vm", os.path.join(HERE, "../../scripts/lib/vcpumap.py"))
vm = importlib.util.module_from_spec(spec); spec.loader.exec_module(vm)
checks = fails = 0
def check(name, cond):
    global checks, fails
    checks += 1; fails += 0 if cond else 1
    print(("ok   " if cond else "FAIL ") + name)
S = 10 * 10**9
def trial(k, tid, extra=None):
    d = {100: 5 * 10**6, 101: 10**6, 102: 2 * 10**6, 103: 10**6, 104: 10**6, 105: 0}
    d[tid] = int(9.9e9)
    if extra: d.update(extra)
    return {"k": k, "deltas_ns": d}
def main():
    # identify one trial
    check("identify_unique", vm.identify(trial(0, 101), S) == (101, "ok"))
    check("identify_exact_80_percent_counts", vm.identify({"k": 1, "deltas_ns": {7: 8 * 10**9, 8: 0}}, S) == (7, "ok"))
    check("identify_below_80_none", vm.identify({"k": 1, "deltas_ns": {7: 8 * 10**9 - 1, 8: 0}}, S) == (None, "none"))
    check("identify_two_candidates_ambiguous", vm.identify(trial(0, 101, {102: int(8.5e9)}), S) == (None, "ambiguous"))
    # whole mapping
    good = [trial(0, 101), trial(1, 102), trial(2, 103), trial(3, 104)] * 2
    m = vm.mapping(good, S)
    check("mapping_ok", m["status"] == "ok" and m["map"] == {"0": 101, "1": 102, "2": 103, "3": 104})
    bad = good[:4] + [trial(0, 102), trial(1, 101), trial(2, 103), trial(3, 104)]
    check("mapping_inconsistent_between_repeats", vm.mapping(bad, S)["status"] == "inconsistent")
    dup = [trial(0, 101), trial(1, 101), trial(2, 103), trial(3, 104)] * 2
    check("mapping_not_one_to_one", vm.mapping(dup, S)["status"] == "not_one_to_one")
    miss = good[:7]
    check("mapping_missing_repeat", vm.mapping(miss, S)["status"] == "incomplete")
    amb = good[:7] + [trial(3, 104, {103: int(9e9)})]
    check("mapping_ambiguous_trial", vm.mapping(amb, S)["status"] == "ambiguous")
    # schedstat parsing
    check("parse_schedstat", vm.parse_schedstat("123 456 7\n") == (123, 456, 7))
    check("parse_schedstat_bad", vm.parse_schedstat("x") is None and vm.parse_schedstat("") is None)
    print(f"tests/scripts/test_vcpumap.py: {checks} checks, {fails} failed")
    return 1 if fails else 0
if __name__ == "__main__":
    sys.exit(main())
