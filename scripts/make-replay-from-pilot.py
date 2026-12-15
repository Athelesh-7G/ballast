#!/usr/bin/env python3
"""scripts/make-replay-from-pilot.py: build Ballast Cockpit replay fixtures (schema ballast-replay/1) from recorded data.

Run with `python3 -I`. Every number in the output is computed here from the input files; nothing is typed in.

  make-replay-from-pilot.py pilot TRIAL_DIR --out FILE --functions config/functions.json --lock workloads/images.lock.json
                            [--max-cycles N] [--max-points 2000] [--note TEXT] [--label TEXT] [--scenario R1]
      TRIAL_DIR is one A13 pilot trial directory (results/raw/a13-bN-.../tNN-COND-on) holding trial.json and the
      *_lka_steer / *_actuator_gw / *_vehicle_plant / *_mirror_ctl CSV + meta files. Evidence "E-Q" (QNX on QEMU).
      There is no supervisor in a pilot trial: no decision events, no journal. A C2 trial is the rc2 candidate on CPU 1
      beside lka_steer; nothing aborts it. Clock: guest CLOCK_MONOTONIC (the ts_us columns); t_us = ts_us - lka t0_us
      (the release instant of lka cycle 0, from the lka .meta). Samples before t0 are dropped.
      The series and the counts cover lka cycles [0, N) (--max-cycles, default all). lka e2e_us comes from the
      actuator_gw verdict row of the cycle (e2e_us, -1 = no command by the deadline -> JSON null, "censored").
      late = gw late flag; warn = FRESH and e2e_us > warn_us (the scripts/summarize.py rule). A series keeps every
      late and every warn cycle; the rest is downsampled by bucket maximum. If late + warn cycles alone exceed
      --max-points the script stops (exit 3) instead of dropping any: pass a smaller --max-cycles.
      run.pilot_window_counts repeats the counts over cycles [warmup, warmup+measured) of trial.json/a13.json defaults
      (200..6199) so they can be checked against results/qnx/a13-pilot.md.

  make-replay-from-pilot.py sim TRACE --out FILE --manifest MANIFEST.json [--note TEXT] [--label TEXT] [--scenario R1]
      TRACE is a ballast-sim trace (sim/golden/*.trace). Evidence "SIM": host simulator, no QNX timing. The simulator
      has no per-cycle response times: series.lka is empty and run.windows holds the per-window counts
      (SMP sig=fn: a = budget samples, b = late, c = warnings; docs/SIM_SPEC.md S-11). match_key = sha256 over
      scenario, seed, spec, manifest file bytes and profiles (NOT the policy), so the two policies of one scenario
      and seed pair up in the A/B view.

Exit 0 ok, 2 bad input, 3 preservation rule cannot be met."""
import argparse, csv, glob, hashlib, json, os, sys

SCHEMA = "ballast-replay/1"
EVENT_TYPES = {"CHECK", "IMPORT", "STAGE", "START", "VALIDATE", "PROMOTE", "WATCH", "COMMITTED", "ROLLED_BACK",
               "REJECTED", "HEALTH", "FIRST_WARN", "FIRST_MISS", "DECISION", "CONTAIN", "STOP", "ROUTE", "JOURNAL",
               "CRASH", "RESTART", "RECOVER"}


class InputError(Exception):
    pass


class PreserveError(Exception):
    pass


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def sha256_json(obj):
    return hashlib.sha256(json.dumps(obj, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def read_meta(path):
    out = {}
    with open(path) as f:
        for ln in f:
            ln = ln.rstrip("\n")
            if "=" in ln:
                k, v = ln.split("=", 1)
                out[k] = v
    return out


def one(trial_dir, pattern):
    m = sorted(glob.glob(os.path.join(trial_dir, pattern)))
    if len(m) != 1:
        raise InputError(f"{trial_dir}: expected one {pattern}, found {len(m)}")
    return m[0]


def downsample(n, must, score, max_points):
    """Indices to keep out of range(n): every index in `must`, plus, for the remaining budget, the index with the
    highest score(i) in each of equal buckets over the non-must indices (peak preserving). Sorted."""
    must = sorted(set(must))
    if len(must) > max_points:
        raise PreserveError(f"{len(must)} points must be kept but at most {max_points} are allowed")
    if n <= max_points:
        return list(range(n))
    must_set = set(must)
    rest = [i for i in range(n) if i not in must_set]
    budget = max_points - len(must)
    keep = list(must)
    if budget > 0 and rest:
        size = len(rest) / budget
        for b in range(budget):
            lo, hi = int(b * size), int((b + 1) * size)
            if hi <= lo:
                continue
            keep.append(max(rest[lo:hi], key=score))
    return sorted(set(keep))


# ---------------------------------------------------------------- pilot (E-Q)

def build_pilot(a):
    td = os.path.abspath(a.trial_dir)
    trial = json.load(open(os.path.join(td, "trial.json")))
    funcs = json.load(open(a.functions))
    lock = json.load(open(a.lock))["images"]
    lka_meta = read_meta(one(td, "*_lka_steer.meta"))
    gw_meta = read_meta(one(td, "*_actuator_gw.meta"))
    mir_meta = read_meta(one(td, "*_mirror_ctl.csv.meta"))
    t0 = int(lka_meta["t0_us"])
    boot = lka_meta["boot_id"]
    run_id = trial["run_id"]
    lka_rows = list(csv.DictReader(open(one(td, "*_lka_steer.csv"))))
    gw_by = {}
    for r in csv.DictReader(open(one(td, "*_actuator_gw.csv"))):
        c = int(r["cycle"])
        if c in gw_by:
            raise InputError(f"two gw verdict rows for cycle {c}")
        gw_by[c] = r
    deadline_us = int(a.deadline_us)
    warn_us = int(a.warn_us)
    ncyc = len(lka_rows) if a.max_cycles is None else min(a.max_cycles, len(lka_rows))
    lka_rows = sorted(lka_rows, key=lambda r: int(r["cycle"]))

    # per cycle: t (release instant), e2e (None = censored), late, warn, fn_state
    cyc = []
    for r in lka_rows:
        c = int(r["cycle"])
        g = gw_by.get(c)
        rel = int(r["release_us"]) - t0
        if g is None:
            cyc.append({"c": c, "t": rel, "e": None, "late": 1, "warn": 0, "fresh": 0, "state": None, "missing": 1})
            continue
        e = int(g["e2e_us"])
        fresh = int(g["fresh"])
        cyc.append({"c": c, "t": rel, "e": e if e >= 0 else None, "late": int(g["late"]),
                    "warn": 1 if (fresh and e > warn_us) else 0, "fresh": fresh, "state": g["fn_state"], "missing": 0})

    def counts(lo, hi):
        sel = [x for x in cyc if lo <= x["c"] < hi]
        return {"lka_cycles": len(sel), "lka_late": sum(x["late"] for x in sel) ,
                "lka_warn": sum(x["warn"] for x in sel), "lka_no_verdict": sum(x["missing"] for x in sel),
                "lka_censored": sum(1 for x in sel if x["e"] is None)}

    win = [x for x in cyc if x["c"] < ncyc]
    must = [i for i, x in enumerate(win) if x["late"] or x["warn"] or x["e"] is None]
    keep = downsample(len(win), must, lambda i: win[i]["e"] if win[i]["e"] is not None else 10 ** 9, a.max_points)
    period_us = int(funcs["functions"]["lka_steer"]["period_ms"]) * 1000
    end_us = (win[-1]["t"] + period_us) if win else 0
    lka = {"t_us": [win[i]["t"] for i in keep], "e2e_us": [win[i]["e"] for i in keep],
           "warn_us": warn_us, "deadline_us": deadline_us}

    # plant
    prow = []
    for r in csv.DictReader(open(one(td, "*_vehicle_plant.csv"))):
        t = int(r["ts_us"]) - t0
        if t < 0 or t >= end_us:
            continue
        prow.append((t, float(r["e_y"]), float(r["tlc_ms"]), float(r["delta_applied"]), float(r["s"]), float(r["e_psi"])))
    pkeep = downsample(len(prow), [], lambda i: abs(prow[i][1]), a.max_points)
    plant = {"t_us": [prow[i][0] for i in pkeep], "e_y": [prow[i][1] for i in pkeep],
             "tlc_ms": [prow[i][2] for i in pkeep], "delta": [prow[i][3] for i in pkeep]}
    plant_aux = {"s": [prow[i][4] for i in pkeep], "e_psi": [prow[i][5] for i in pkeep],
                 "note": "aligned index by index with series.plant.t_us (arc length s in m, heading error e_psi in rad)"}

    # mirror
    mrow = []
    for r in csv.DictReader(open(one(td, "*_mirror_ctl.csv"))):
        t = int(r["release_us"]) - t0
        if t < 0 or t >= end_us:
            continue
        mrow.append((t, int(r["response_us"]), int(r["late"]), int(r["warn"])))
    mkeep = downsample(len(mrow), [i for i, m in enumerate(mrow) if m[2] or m[3]], lambda i: mrow[i][1], a.max_points)
    mirror = {"t_us": [mrow[i][0] for i in mkeep], "e2e_us": [mrow[i][1] for i in mkeep]}
    mirror_lines = {"warn_us": int(mir_meta["warn_us"]), "deadline_us": int(mir_meta["deadline_us"]), "source": "mirror_ctl .meta"}

    # events
    ev = []
    cond = trial["condition"]
    cand = None
    if trial.get("candidate"):
        variant = trial["candidate"].split()[0]
        cfg_path = os.path.join(td, "cand-config.json")
        cfg = json.load(open(cfg_path)) if os.path.exists(cfg_path) else {}
        image = cfg.get("config", {}).get("image", {}).get("image")
        mask = cfg.get("config", {}).get("qnx", {}).get("resources", {}).get("cpu_affinity")
        health_path = os.path.join(td, "cand-health.txt")
        health = None
        if os.path.exists(health_path):
            health = json.loads(open(health_path).read().splitlines()[0])
        lk = lock.get("telematics-agent-" + variant)
        cpu = None
        if mask:
            m = int(mask, 16)
            cpu = [b for b in range(32) if m >> b & 1]
            cpu = cpu[0] if len(cpu) == 1 else cpu
        cand = {"variant": variant, "image": image, "cpu_mask": mask, "cpu": cpu, "lock": lk, "health": health}
        start_txt = open(os.path.join(td, "cand-start.txt")).read().strip() if os.path.exists(os.path.join(td, "cand-start.txt")) else None
        ev.append({"t_us": 0, "type": "START", "seq": None, "detail": {
            "what": "candidate container started by the pilot harness before lka cycle 0 (no guest timestamp recorded; "
                    "shown at t = 0, meaning at or before)",
            "cand_start": start_txt, "image": image, "cpu_affinity": mask,
            "version": health.get("version") if health else None,
            "worker": health.get("worker") if health else None, "source": "cand-start.txt, cand-config.json, cand-health.txt"}})
    first_warn = next((x for x in win if x["warn"]), None)
    first_miss = next((x for x in win if x["late"]), None)
    if first_warn:
        ev.append({"t_us": first_warn["t"], "type": "FIRST_WARN", "seq": None, "detail": {
            "cycle": first_warn["c"], "e2e_us": first_warn["e"], "warn_us": warn_us, "source": "actuator_gw.csv"}})
    if first_miss:
        ev.append({"t_us": first_miss["t"], "type": "FIRST_MISS", "seq": None, "detail": {
            "cycle": first_miss["c"], "e2e_us": first_miss["e"], "deadline_us": deadline_us,
            "censored": first_miss["e"] is None, "source": "actuator_gw.csv (late=1)"}})
    prev = None
    for x in win:
        if x["state"] is not None and x["state"] != prev:
            g = gw_by[x["c"]]
            ev.append({"t_us": int(g["ts_us"]) - t0, "type": "HEALTH", "seq": None, "detail": {
                "signal": "actuator_gw fn_state (LKA function)", "from": prev, "to": x["state"], "cycle": x["c"],
                "source": "actuator_gw.csv"}})
            prev = x["state"]
    # lane departure (vehicle effect): first plant sample with |e_y| > departure_m
    dep = float(funcs["vehicle_plant"]["departure_m"])
    first_dep = next((p for p in prow if abs(p[1]) > dep), None)
    if first_dep:
        ev.append({"t_us": first_dep[0], "type": "HEALTH", "seq": None, "detail": {
            "signal": "vehicle_plant lateral offset", "what": "lane departure", "e_y_m": first_dep[1],
            "departure_m": dep, "s_m": first_dep[4], "source": "vehicle_plant.csv"}})
    ev.sort(key=lambda e: e["t_us"])

    env = trial.get("environment", {})
    thr = open(os.path.join(td, "throttle-check.txt")).read() if os.path.exists(os.path.join(td, "throttle-check.txt")) else ""
    thr_delta = 0 if "throttle_increased False" in thr else (1 if "throttle_increased True" in thr else None)
    started_wall = None
    for s in env.get("host_cpu", {}).get("samples", []):
        if s.get("label") == "start":
            started_wall = s.get("wall")
    lk = cand["lock"] if cand else None
    ident = {"kind": "a13-pilot-trial", "run_id": run_id, "trial_id": trial["trial_id"], "condition": cond,
             "seed": trial.get("seed"), "boot_id": boot, "candidate_archive_sha256": lk["archive_sha256"] if lk else None,
             "cpu_affinity": cand["cpu_mask"] if cand else None}
    full = counts(0, len(cyc))
    pw = counts(a.warmup, a.warmup + a.measured)
    out = {
        "schema": SCHEMA,
        "run": {
            "run_id": run_id, "scenario": a.scenario, "policy": "readiness_only",
            "candidate": (cand["health"] or {}).get("version") if cand else None,
            "previous": None,
            "placement_cpu": cand["cpu"] if cand else None,
            "candidate_digest": ("sha256:" + lk["archive_sha256"]) if lk else None,
            "match_key": sha256_json(ident), "boot_id": boot, "evidence": "E-Q",
            "simulated": ["vehicle_plant", "vehicle_mode"],
            "preconditions": {"ac_online": None, "power_profile": env.get("power_profile"),
                              "no_turbo": int(env["host_turbo_check"]["no_turbo"]) if env.get("host_turbo_check") else None,
                              "timing_ready": trial.get("timing_ready") == "TIMING-READY",
                              "thermal_throttle_delta": thr_delta},
            "started_wall": started_wall,
            "label": a.label or f"A13 pilot {cond} ({trial['trial_id']})",
            "note": a.note or "recorded pilot run, no supervisor",
            "condition": cond, "trial_id": trial["trial_id"], "source_dir": os.path.relpath(td, a.rel_root) if a.rel_root else os.path.basename(td),
            "clock": "guest CLOCK_MONOTONIC, t_us = ts_us - lka t0_us (release of cycle 0)",
            "window": f"lka cycles 0..{ncyc - 1} ({ncyc} cycles, {end_us} us)",
            "full_run_counts": full,
            "pilot_window_counts": dict(pw, window=f"cycles {a.warmup}..{a.warmup + a.measured - 1}"),
            "gw_meta": {k: gw_meta.get(k) for k in ("late_total", "fresh_total", "final_state", "rows")},
            "residents": {"lka_steer": lka_meta.get("placement"), "actuator_gw": gw_meta.get("placement"),
                          "mirror_ctl": mir_meta.get("placement")},
            "road": {"bend_start_m": funcs["vehicle_plant"]["bend_start_m"],
                     "bend_kappa_per_m": funcs["vehicle_plant"]["bend_kappa_per_m"],
                     "departure_m": dep, "v_mps": funcs["vehicle_plant"]["v_mps"], "source": "config/functions.json"},
            "series_notes": "lka e2e_us null = no command by the deadline (censored, counted late); plant tlc_ms -1 = no crossing predicted",
            "match_key_inputs": ident,
            "plant_aux": plant_aux,
            "mirror_lines": mirror_lines,
        },
        "events": ev,
        "series": {"lka": lka, "plant": plant, "mirror": mirror},
        "counts": {k: v for k, v in counts(0, ncyc).items() if k in ("lka_cycles", "lka_late", "lka_warn")},
        "journal_tail": [],
    }
    out["run"]["window_counts_extra"] = {k: v for k, v in counts(0, ncyc).items() if k not in ("lka_cycles", "lka_late", "lka_warn")}
    return out


# ---------------------------------------------------------------- simulator (SIM)

STATE_EVENTS = {"CHECK", "IMPORT", "STAGE", "START", "VALIDATE", "PROMOTE", "WATCH", "COMMITTED", "ROLLED_BACK", "REJECTED"}
EFFECT_EVENTS = {"contain": "CONTAIN", "stop_graceful": "STOP", "stop": "STOP", "stop_forced": "STOP", "route": "ROUTE",
                 "route_restore": "ROUTE", "route_switch": "ROUTE"}


def kv(s):
    d = {}
    for tok in s.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            d[k] = int(v) if v.lstrip("-").isdigit() else v
    return d


def build_sim(a):
    lines = open(a.trace).read().splitlines()
    head = {}
    for ln in lines:
        if ln.startswith("# ") and "=" in ln and not ln.startswith("# inv") and not ln.startswith("# end"):
            head.update(kv(ln[2:]))
    for k in ("scenario", "seed", "policy", "manifest"):
        if k not in head:
            raise InputError(f"{a.trace}: header has no {k}")
    man = json.load(open(a.manifest))
    step_t = {}
    ev, journal, windows = [], [], []
    jtimes = {}
    first_warn = first_miss = None
    end = next((kv(l[6:]) for l in lines if l.startswith("# end ")), {})
    inv = [l[6:] for l in lines if l.startswith("# inv ")]
    for ln in lines:
        if ln.startswith("#"):
            continue
        f = ln.split(" ", 3)
        if f[0] == "EV":
            step, t = int(f[1]), int(f[2])
            step_t[step] = t
            rest = f[3] if len(f) > 3 else ""
            name = rest.split(" ", 1)[0]
            d = kv(rest)
            if name == "SMP" and d.get("sig") == "fn":
                windows.append({"t_us": t, "fn": d["fn"], "budget": d["a"], "late": d["b"], "warn": d["c"]})
                if d["fn"] == 0 and d["c"] > 0 and first_warn is None:
                    first_warn = {"t_us": t, "type": "FIRST_WARN", "seq": None, "detail": {"window_end_us": t, "warn_in_window": d["c"], "budget_samples": d["a"], "source": ln}}
                if d["fn"] == 0 and d["b"] > 0 and first_miss is None:
                    first_miss = {"t_us": t, "type": "FIRST_MISS", "seq": None, "detail": {"window_end_us": t, "late_in_window": d["b"], "budget_samples": d["a"], "source": ln}}
            elif name == "CMP":
                k = EFFECT_EVENTS.get(d.get("kind"))
                if k:
                    ev.append({"t_us": t, "type": k, "seq": None, "detail": dict(d, record=ln)})
        elif f[0] == "ST":
            step = int(f[1])
            to = f[3] if len(f) > 3 else ""
            if to in STATE_EVENTS:
                ev.append({"t_us": step_t.get(step, 0), "type": to, "seq": None, "detail": {"from": f[2], "to": to, "step": step, "record": ln}})
        elif f[0] == "AC" and len(f) > 3 and f[3].startswith("J "):
            step = int(f[1])
            d = kv(f[3][2:])
            t = step_t.get(step, 0)
            journal.append({"seq": d.get("rec"), "type": d.get("type"), "text": f[3][2:]})
            jtimes[str(d.get("rec"))] = t
            if d.get("type") == "DECISION" and d.get("name") in ("rollback", "promote", "commit", "terminal", "reject"):
                ev.append({"t_us": t, "type": "DECISION", "seq": d.get("rec"), "detail": dict(d, record=ln)})
    for x in (first_warn, first_miss):
        if x:
            ev.append(x)
    order = {"FIRST_WARN": 0, "FIRST_MISS": 1}
    ev.sort(key=lambda e: (e["t_us"], order.get(e["type"], 2)))
    fn0 = [w for w in windows if w["fn"] == 0]
    profiles = str(head.get("profiles", ""))
    ident = {"kind": "ballast-sim", "scenario": head["scenario"], "seed": head["seed"], "spec": head.get("spec"),
             "manifest_file": os.path.basename(a.manifest), "manifest_sha256": sha256_file(a.manifest), "profiles": profiles}
    cpu = man.get("placement", {}).get("cpu_affinity")
    out = {
        "schema": SCHEMA,
        "run": {
            "run_id": f"sim-sc{head['scenario']}-seed{head['seed']}-{head['policy']}",
            "scenario": a.scenario, "policy": "ballast" if head["policy"] == "full" else head["policy"],
            "candidate": man.get("version", {}).get("to"), "previous": man.get("version", {}).get("from"),
            "placement_cpu": cpu[0] if isinstance(cpu, list) and len(cpu) == 1 else cpu,
            "candidate_digest": None, "match_key": sha256_json(ident), "boot_id": None, "evidence": "SIM",
            "simulated": ["host_simulator", "timing_model", "containers", "route_switch", "vehicle_mode"],
            "preconditions": {"ac_online": None, "power_profile": None, "no_turbo": None, "timing_ready": None,
                              "thermal_throttle_delta": None},
            "started_wall": None,
            "label": a.label or f"simulator scenario {head['scenario']}, seed {head['seed']}, policy {head['policy']}",
            "note": a.note or "host simulator trace (docs/SIM_SPEC.md): decision logic only, no QNX timing; window counts, not response times",
            "sim": {"trace": os.path.basename(a.trace), "spec": head.get("spec"), "config_digest": head.get("config_digest"),
                    "profiles": profiles, "end": end, "invariants": inv},
            "windows": windows,
            "journal_times": jtimes,
            "match_key_inputs": ident,
        },
        "events": ev,
        "series": {"lka": {"t_us": [], "e2e_us": [], "warn_us": a.warn_us, "deadline_us": a.deadline_us}},
        "counts": {"lka_cycles": sum(w["budget"] for w in fn0), "lka_late": sum(w["late"] for w in fn0),
                   "lka_warn": sum(w["warn"] for w in fn0)},
        "journal_tail": journal[-a.journal_tail:],
    }
    out["run"]["series_notes"] = ("warn_us/deadline_us are the --warn-us/--deadline-us lines (frozen warn_us of "
                                  "results/qnx/a13-warn-us.md, plan deadline); the simulator emits no per-cycle e2e, so "
                                  "series.lka is empty")
    return out


def validate(doc):
    if doc.get("schema") != SCHEMA:
        raise InputError("schema")
    for e in doc["events"]:
        if e["type"] not in EVENT_TYPES:
            raise InputError(f"bad event type {e['type']}")
    for name, s in doc["series"].items():
        n = len(s["t_us"])
        for k, v in s.items():
            if isinstance(v, list) and len(v) != n:
                raise InputError(f"series {name}.{k} length {len(v)} != {n}")
        if n > 2000:
            raise InputError(f"series {name} has {n} > 2000 points")
        if any(b < a_ for a_, b in zip(s["t_us"], s["t_us"][1:])):
            raise InputError(f"series {name} t_us not sorted")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("pilot")
    p.add_argument("trial_dir")
    p.add_argument("--out", required=True)
    p.add_argument("--functions", required=True)
    p.add_argument("--lock", required=True)
    p.add_argument("--max-cycles", type=int, default=None)
    p.add_argument("--max-points", type=int, default=2000)
    p.add_argument("--warn-us", type=int, default=3100)
    p.add_argument("--deadline-us", type=int, default=5000)
    p.add_argument("--warmup", type=int, default=200)
    p.add_argument("--measured", type=int, default=6000)
    p.add_argument("--scenario", default="R1")
    p.add_argument("--note")
    p.add_argument("--label")
    p.add_argument("--rel-root", default=None, help="print source_dir relative to this directory")
    s = sub.add_parser("sim")
    s.add_argument("trace")
    s.add_argument("--out", required=True)
    s.add_argument("--manifest", required=True)
    s.add_argument("--scenario", default="R1")
    s.add_argument("--journal-tail", type=int, default=40)
    s.add_argument("--warn-us", type=int, default=3100)
    s.add_argument("--deadline-us", type=int, default=5000)
    s.add_argument("--note")
    s.add_argument("--label")
    a = ap.parse_args()
    if getattr(a, "max_points", 2000) > 2000 or getattr(a, "max_points", 2000) < 10:
        print("--max-points must be 10..2000", file=sys.stderr)
        return 2
    try:
        doc = build_pilot(a) if a.cmd == "pilot" else build_sim(a)
        validate(doc)
    except PreserveError as e:
        print(f"preservation rule: {e}; use a smaller --max-cycles", file=sys.stderr)
        return 3
    except (InputError, OSError, KeyError, ValueError) as e:
        print(f"bad input: {e!r}", file=sys.stderr)
        return 2
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "w") as f:
        json.dump(doc, f, separators=(",", ":"))
        f.write("\n")
    c = doc["counts"]
    print(f"{a.out}: evidence {doc['run']['evidence']} events {len(doc['events'])} "
          f"lka points {len(doc['series']['lka']['t_us'])} cycles {c['lka_cycles']} late {c['lka_late']} warn {c['lka_warn']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
