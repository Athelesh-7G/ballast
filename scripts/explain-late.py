#!/usr/bin/env python3
"""scripts/explain-late.py RUN_DIR... : A8f Task 2.1. For each A8e run directory (results/raw/a8e/<run>/harness/), list
every gw LATE cycle joined with the lka_steer row of that cycle (scripts/lib/late_cycles.py) and the FRESH-only e2e max
(the statistic reported in A8e). Read-only; prints JSON lines. deadline_us comes from the run's lka_steer.meta or, if
absent, from build/a8/a8.params."""
import csv, json, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "lib"))
import late_cycles as L  # noqa: E402


def rows(p):
    with open(p) as f:
        return list(csv.DictReader(l for l in f if not l.startswith("#")))


def kv(p):
    return dict(l.rstrip("\n").split("=", 1) for l in open(p) if "=" in l and not l.startswith("#")) if os.path.exists(p) else {}


for d in sys.argv[1:]:
    h = os.path.join(d, "harness")
    gm = kv(os.path.join(h, "actuator_gw.meta"))
    dl = int(kv(os.path.join(h, "lka_steer.meta")).get("deadline_us") or kv("build/a8/a8.params")["deadline_us"])
    g, l = rows(os.path.join(h, "actuator_gw.csv")), rows(os.path.join(h, "lka_steer.csv"))
    print(json.dumps({"run": os.path.basename(d.rstrip("/")), "deadline_us": dl, "late_cycles": L.late_cycles(g, l, dl), "fresh_e2e_max_us": L.fresh_e2e_max(g),
                      "gw_meta": {k: gm.get(k) for k in ("discarded", "race_discarded", "final_state")}}, sort_keys=True))
