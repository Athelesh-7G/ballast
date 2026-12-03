#!/usr/bin/env python3
"""Tests of scripts/lib/exactci.py (A8c Amendment 1): exact Poisson 95 % interval, Clopper-Pearson interval and the
conditional-binomial rate ratio, against published reference values (Garwood 1936 / standard tables;
Clopper-Pearson tables), plus edge cases (k = 0, k = n, k2 = 0, k1 + k2 = 0)."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("ci", os.path.join(HERE, "../../scripts/lib/exactci.py"))
ci = importlib.util.module_from_spec(spec); spec.loader.exec_module(ci)
checks = fails = 0
def check(name, cond):
    global checks, fails
    checks += 1; fails += 0 if cond else 1
    print(("ok   " if cond else "FAIL ") + name)
def near(a, b, tol=1e-3):
    return abs(a - b) <= tol
def main():
    # exact Poisson (Garwood) 95 % limits for the count
    for k, lo, hi in [(0, 0.0, 3.6889), (1, 0.0253, 5.5716), (2, 0.2422, 7.2247), (5, 1.6235, 11.6683), (10, 4.7954, 18.3904), (20, 12.2165, 30.8884)]:
        l, h = ci.poisson_exact(k)
        check(f"poisson_k{k}", near(l, lo) and near(h, hi))
    l, h = ci.poisson_exact(1000)
    check("poisson_large_k1000", near(l, 938.97, 0.05) and near(h, 1063.95, 0.05))
    # Clopper-Pearson 95 %
    for k, n, lo, hi in [(0, 10, 0.0, 0.3085), (1, 10, 0.00253, 0.4450), (5, 10, 0.1871, 0.8129), (10, 10, 0.6915, 1.0), (3, 20, 0.0321, 0.3789)]:
        l, h = ci.clopper_pearson(k, n)
        check(f"cp_{k}_of_{n}", near(l, lo, 2e-4) and near(h, hi, 2e-4))
    check("cp_bad_input", ci.clopper_pearson(3, 2) is None and ci.clopper_pearson(-1, 5) is None)
    # rate per 100000 wakes
    r = ci.rate_per(10, 100000)
    check("rate_per_100k", near(r["rate"], 10.0) and near(r["lo"], 4.7954) and near(r["hi"], 18.3904))
    check("rate_zero_exposure", ci.rate_per(0, 0)["rate"] is None)
    # rate ratio from the conditional binomial
    rr = ci.rate_ratio(10, 10000, 10, 10000)
    check("ratio_equal", rr["estimable"] and near(rr["ratio"], 1.0) and near(rr["lo"], 0.2720 / 0.7280, 2e-3) and near(rr["hi"], 0.7280 / 0.2720, 2e-2))  # CP 10 of 20: 0.2720-0.7280
    rr = ci.rate_ratio(5, 20000, 5, 10000)  # exposure scaling: same counts, double exposure -> half the rate
    check("ratio_exposure_scaled", near(rr["ratio"], 0.5))
    rr = ci.rate_ratio(4, 10000, 0, 10000)
    check("ratio_k2_zero_not_estimable_with_lower_bound", not rr["estimable"] and rr["ratio"] is None and rr["lo"] > 0 and rr["hi"] is None)
    rr = ci.rate_ratio(0, 10000, 0, 10000)
    check("ratio_no_events", not rr["estimable"] and rr["lo"] is None and rr["hi"] is None)
    rr = ci.rate_ratio(0, 10000, 6, 10000)
    check("ratio_k1_zero_estimable_zero", rr["estimable"] and rr["ratio"] == 0.0 and rr["lo"] == 0.0 and rr["hi"] > 0)
    # interval relations used by the classification
    check("relation_below", ci.relation((1, 2), (3, 4)) == "below")
    check("relation_above", ci.relation((5, 6), (3, 4)) == "above")
    check("relation_overlap_touching", ci.relation((1, 3), (3, 4)) == "overlap")
    check("relation_overlap_inside", ci.relation((3.2, 3.5), (3, 4)) == "overlap")
    print(f"tests/scripts/test_exactci.py: {checks} checks, {fails} failed")
    return 1 if fails else 0
if __name__ == "__main__":
    sys.exit(main())
