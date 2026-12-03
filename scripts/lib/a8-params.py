#!/usr/bin/env python3
"""A8: render config/functions.json into the key=value parameter file the harness processes read.

    a8-params.py render [CONFIG]                 -> key=value text on stdout
    a8-params.py capacity [CONFIG] --free-mb N   -> record/CSV capacity report against N MiB free RAM

The processes have no built-in defaults (vehicle/common/bv_params.c): every key below must be present.
Record capacities are derived here (one place) from run.max_duration_s, the periods and run.record_margin.
Standard library only.
"""
import argparse
import hashlib
import json
import math
import os
import sys

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DEFAULT_CONFIG = os.path.join(REPO, "config", "functions.json")


def load(path):
    raw = open(path, "rb").read()
    return json.loads(raw), hashlib.sha256(raw).hexdigest()


def plant_extra_us(c):
    """Time the plant runs beyond the lka duration: startup wait, t0 lead and the end grace."""
    r = c["run"]
    return int(r["attach_timeout_ms"]) * 1000 + int(c["lka_steer"]["start_lead_ms"]) * 1000 + int(r["end_grace_ms"]) * 1000


def capacities(c):
    f = c["functions"]["lka_steer"]
    r = c["run"]
    period_us = int(f["period_ms"]) * 1000
    dur_us = int(r["max_duration_s"]) * 1_000_000
    margin = float(r["record_margin"])
    lka = math.ceil(math.ceil(dur_us / period_us) * margin)
    gw = math.ceil(math.ceil((dur_us + int(r["end_grace_ms"]) * 1000) / period_us) * margin)
    wake_us = int(c["vehicle_plant"]["wake_ms"]) * 1000
    plant = math.ceil(math.ceil((dur_us + plant_extra_us(c)) / wake_us) * margin)
    return lka, gw, plant


def render(c, sha):
    f = c["functions"]["lka_steer"]
    l, ctl, g, p, pl, r = c["lka_steer"], c["controller"], c["actuator_gw"], c["vehicle_plant"], c["placement"], c["run"]
    assert f["cpu"] == pl["lka_steer"]["cpu"], "functions.lka_steer.cpu must equal placement.lka_steer.cpu"
    for k in ("lka_steer", "actuator_gw", "vehicle_plant"):
        assert pl[k]["policy"] == "FIFO", "A8 supports SCHED_FIFO only"
    lka_cap, gw_cap, plant_cap = capacities(c)
    ms = lambda v: int(v) * 1000
    kv = [
        ("period_us", ms(f["period_ms"])), ("deadline_us", ms(f["deadline_ms"])), ("warn_us", ms(f["warn_ms"])),
        ("work_us", int(l["work_us"])), ("start_lead_us", ms(l["start_lead_ms"])), ("max_plant_age_us", ms(l["max_plant_age_ms"])),
        ("k_y", repr(float(ctl["k_y"]))), ("k_psi", repr(float(ctl["k_psi"]))),
        ("ring_capacity", int(g["ring_capacity"])), ("degrade_window", int(g["degrade_window"])), ("degrade_late", int(g["degrade_late"])),
        ("unavail_window", int(g["unavail_window"])), ("unavail_late", int(g["unavail_late"])),
        ("degraded_max_us", ms(g["degraded_max_ms"])), ("recover_window", int(g["recover_window"])),
        ("unavail_recover_window", int(g["unavail_recover_window"])), ("ramp_us", ms(g["ramp_ms"])),
        ("wake_us", ms(p["wake_ms"])), ("substep_us", ms(p["substep_ms"])), ("max_substeps", int(p["max_substeps"])),
        ("v_mps", repr(float(p["v_mps"]))), ("wheelbase_m", repr(float(p["wheelbase_m"]))),
        ("bend_start_m", repr(float(p["bend_start_m"]))), ("bend_kappa", repr(float(p["bend_kappa_per_m"]))),
        ("delta_max", repr(float(p["delta_max_rad"]))), ("departure_m", repr(float(p["departure_m"]))),
        ("initial_mode", p["initial_mode"]),
        ("lka_cpu", int(pl["lka_steer"]["cpu"])), ("lka_prio", int(pl["lka_steer"]["priority"])),
        ("gw_cpu", int(pl["actuator_gw"]["cpu"])), ("gw_prio", int(pl["actuator_gw"]["priority"])),
        ("plant_cpu", int(pl["vehicle_plant"]["cpu"])), ("plant_prio", int(pl["vehicle_plant"]["priority"])),
        ("timer_pulse_prio", int(pl["timer_pulse_priority"])),
        ("max_duration_s", int(r["max_duration_s"])), ("attach_timeout_us", ms(r["attach_timeout_ms"])),
        ("end_grace_us", ms(r["end_grace_ms"])),
        ("lka_rec_cap", lka_cap), ("gw_rec_cap", gw_cap), ("plant_rec_cap", plant_cap),
        ("region_attach_timeout_us", ms(r["region_attach_timeout_ms"])),
    ]
    out = ["# rendered by scripts/lib/a8-params.py from config/functions.json", f"# config_sha256={sha}"]
    out += [f"{k}={v}" for k, v in kv]
    return "\n".join(out) + "\n"


def capacity_report(c, sha, free_mb):
    r = c["run"]
    lka, gw, plant = capacities(c)
    rows = {"lka_steer": (lka, int(r["lka_csv_row_max_bytes"])), "actuator_gw": (gw, int(r["gw_csv_row_max_bytes"])),
            "vehicle_plant": (plant, int(r["plant_csv_row_max_bytes"]))}
    total = 0
    lines = [f"config_sha256={sha}", f"max_duration_s={r['max_duration_s']} record_margin={r['record_margin']}"]
    for name, (n, b) in rows.items():
        lines.append(f"{name}: capacity {n} rows x max {b} B/row = {n * b} B")
        total += n * b
    free_b = int(free_mb) * 1024 * 1024
    lines.append(f"total CSV bytes per run (upper bound) = {total} ({total / 1048576:.2f} MiB)")
    lines.append(f"free RAM given = {free_mb} MiB; /dev/shmem is RAM-backed (df reports 0, PLATFORM_FACTS A8 (g))")
    budget = free_b // 10
    lines.append(f"rule: CSVs of one run kept in /dev/shmem must use <= 10% of free RAM = {budget} B")
    lines.append("DECISION: " + ("keep durations and capacities from config (fits)" if total <= budget else "REDUCE durations or capacities (does not fit)"))
    return "\n".join(lines) + "\n", total <= budget


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["render", "capacity"])
    ap.add_argument("config", nargs="?", default=DEFAULT_CONFIG)
    ap.add_argument("--free-mb", type=int)
    a = ap.parse_args()
    c, sha = load(a.config)
    if a.cmd == "render":
        sys.stdout.write(render(c, sha))
        return 0
    if a.free_mb is None:
        ap.error("capacity needs --free-mb")
    text, ok = capacity_report(c, sha, a.free_mb)
    sys.stdout.write(text)
    return 0 if ok else 3


if __name__ == "__main__":
    sys.exit(main())
