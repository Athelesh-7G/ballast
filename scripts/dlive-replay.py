#!/usr/bin/env python3
"""scripts/dlive-replay.py: build replay JSON (docs/REPLAY_SCHEMA.md, ballast-replay/1) from ONE live run's raw
directory (results/raw/dlive/<run_id>/, written by scripts/dlive-run.sh). Every number comes from the raw files:
the ballastd event log (mono_us on CLOCK_MONOTONIC), the harness CSVs (ts_us on the same clock), the core trace
(journal records as the core emitted them) and run.json (preconditions).

  dlive-replay.py RAWDIR OUT.json          (prints a one-line summary)

Time base: t_us = mono_us - (ballastd PROCESS mono_us); run start = the supervisor's start. Series points before the
run start are dropped. Series are downsampled to <= 2000 points: every warning (e2e > warn_us) and every late cycle is
kept, the rest are bucket min/max. match_key = sha256 over exactly: start state (previous version and its container
id), candidate digest, placement CPU, worker period, plant parameters digest (the plant 'seed'); never the policy or
times. Late cycles with no command by the deadline (gw fresh = 0) have e2e_us = null."""
import csv, glob, hashlib, json, os, re, sys

WARN, DEADLINE, MAXPTS = 3100, 5000, 2000
SERIES_AFTER_START_US = 25_000_000  # series window end: candidate start + 25 s (counts cover the whole run)
EV_STATES = {"CHECK", "IMPORT", "STAGE", "START", "VALIDATE", "PROMOTE", "WATCH", "COMMITTED", "ROLLED_BACK", "REJECTED"}


def kv(line):
    return dict(re.findall(r'(\w+)=("[^"]*"|\S+)', line))


def downsample(rows, keep, key, n=MAXPTS):
    """rows sorted by t; keep(row) -> must keep; returns <= n rows (kept rows plus per-bucket min/max of key)."""
    if len(rows) <= n:
        return rows
    must = [r for r in rows if keep(r)]
    rest = [r for r in rows if not keep(r)]
    room = max(n - len(must), 2)
    nb = max(room // 2, 1)
    span = (rest[-1][0] - rest[0][0]) / nb if rest else 1
    buckets = {}
    for r in rest:
        b = int((r[0] - rest[0][0]) / span) if span else 0
        buckets.setdefault(min(b, nb - 1), []).append(r)
    out = list(must)
    for b in buckets.values():
        vals = [r for r in b if r[1] is not None]
        if vals:
            out.append(min(vals, key=lambda r: r[key]))
            out.append(max(vals, key=lambda r: r[key]))
    out = sorted(set(out), key=lambda r: r[0])
    if len(must) > n:
        sys.exit(f"error: {len(must)} must-keep points exceed {n}: shorten the series window, never drop late/warn cycles")
    while len(out) > n:  # trim bucket extremes only, never a must-keep point
        drop = next(i for i in range(len(out) - 1, -1, -1) if not keep(out[i]))
        out.pop(drop)
    return out


def main():
    raw, outp = sys.argv[1], sys.argv[2]
    runj = json.load(open(os.path.join(raw, "run.json")))
    rid = runj["run_id"]
    if not runj.get("started_wall"):  # older run.json: the runner log's first line carries the ISO start time
        lp = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(raw)))), "logs", f"dlive-{rid}.txt")
        m = re.search(r" (\d{4}-\d\d-\d\dT[\d:+-]+):", open(lp).readline()) if os.path.exists(lp) else None
        runj["started_wall"] = m.group(1) if m else ""
    logl = [l.rstrip("\n") for l in open(glob.glob(os.path.join(raw, "*.ballastd.log"))[0])]
    proc = [l for l in logl if "ev=PROCESS" in l]
    t0 = int(kv(proc[0])["mono_us"])
    rel = lambda m: int(m) - t0

    events, decisions, journal_recs = [], {}, set()
    for l in logl:
        d = kv(l)
        ev, t = d.get("ev"), rel(d["mono_us"])
        det = {k: v.strip('"') for k, v in d.items() if k not in ("t_us", "mono_us", "ev")}
        typ = None
        if ev == "STATE":
            to = det["to"]
            typ = to if to in EV_STATES else ("DECISION" if to in ("ROLLBACK", "ATTENTION") else None)
        elif ev in ("HEALTH", "FIRST_WARN", "FIRST_MISS", "CONTAIN", "STOP", "ROUTE", "RECOVER"):
            typ = ev
        elif ev == "START_DONE":
            typ, det["phase"] = "START", "done"
        elif ev == "STOP_DONE":
            typ = "STOP"
        elif ev == "REMOVE_PREVIOUS":
            typ = "PROMOTE"
        elif ev == "CHECK":
            typ = "CHECK"
        elif ev == "DECISION":
            typ = "DECISION"
            decisions[det["rec"]] = det
        elif ev == "PROCESS" and l is not proc[0]:
            typ, det["note"] = "RESTART", "supervisor process started again (HAM)"
        elif ev == "JOURNAL":
            typ = "JOURNAL"
        if typ:
            events.append({"t_us": t, "type": typ, "detail": det, "seq": int(det["rec"]) if det.get("rec", "").isdigit() else None})
    # keep only the JOURNAL events that made a DECISION durable (the rest are routine fsyncs)
    drecs = sorted(int(r) for r in decisions)
    keep_j = set()
    for r in drecs:
        js = [e for e in events if e["type"] == "JOURNAL" and int(e["detail"].get("durable_rec", 0)) >= r]
        if js:
            keep_j.add(id(js[0]))
    events = [e for e in events if e["type"] != "JOURNAL" or id(e) in keep_j]
    for e in events:
        if e["type"] == "JOURNAL":
            e["seq"] = int(e["detail"]["durable_rec"])
    for kn, key, pidk in (("kill.txt", "killed_host_mono_us", "victim_pid"), ("kill2.txt", "killed2_host_mono_us", "victim2_pid")):
        kill = os.path.join(raw, kn)
        if os.path.exists(kill):  # R4: kill 1 (after START); R6: kill 2 (the restarted supervisor, during recovery)
            k = kv(open(kill).read().replace("\n", " "))
            if key in k:
                events.append({"t_us": rel(k[key]), "type": "CRASH",
                               "detail": {"signal": "SIGKILL", "victim_pid": k.get(pidk, ""), "kill": 1 if kn == "kill.txt" else 2},
                               "seq": None})
    events.sort(key=lambda e: e["t_us"])

    def csv_rows(pat):
        f = glob.glob(os.path.join(raw, pat))
        return list(csv.DictReader(open(f[0]))) if f else []

    st0 = [e["t_us"] for e in events if e["type"] == "START" and e["detail"].get("phase") != "done"]
    s_end = (st0[0] + SERIES_AFTER_START_US) if st0 else 10**15
    gw = csv_rows("*_actuator_gw.csv")
    lka = []
    for r in gw:
        t = rel(r["ts_us"])
        if t < 0:
            continue
        e2e = int(r["e2e_us"]) if r["fresh"] == "1" and int(r["e2e_us"]) >= 0 else None
        lka.append((t, e2e, int(r["late"]), int(e2e is not None and e2e > WARN)))
    full = {"cycles": len(lka), "late": sum(x[2] for x in lka), "warn": sum(x[3] for x in lka)}
    lw = [x for x in lka if x[0] <= s_end]  # counts.lka_* = the series window (series and counts agree)
    cyc, late, warn = len(lw), sum(x[2] for x in lw), sum(x[3] for x in lw)
    lka_ds = downsample([x for x in lka if x[0] <= s_end], lambda r: r[2] or r[3], 1)
    plant = []
    for r in csv_rows("*_vehicle_plant.csv"):
        t = rel(r["ts_us"])
        if 0 <= t <= s_end:
            plant.append((t, float(r["e_y"]), float(r["tlc_ms"]), float(r["delta_applied"]), float(r["s"]), float(r["e_psi"])))
    plant_ds = downsample(plant, lambda r: False, 1) if plant else []
    funcs = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "config", "functions.json")))
    vp = funcs["vehicle_plant"]
    prev = None
    for r in gw:
        t = rel(r["ts_us"])
        if t >= 0 and r["fn_state"] != prev:
            events.append({"t_us": t, "type": "HEALTH", "seq": None, "detail": {"signal": "actuator_gw fn_state (LKA function)",
                           "from": prev, "to": r["fn_state"], "cycle": int(r["cycle"]), "source": "actuator_gw.csv"}})
            prev = r["fn_state"]
    dep = float(vp["departure_m"])
    fd = next((p for p in plant if abs(p[1]) > dep), None)
    if fd:
        events.append({"t_us": fd[0], "type": "HEALTH", "seq": None, "detail": {"signal": "vehicle_plant lateral offset",
                       "what": "lane departure", "e_y_m": fd[1], "departure_m": dep, "s_m": fd[4], "source": "vehicle_plant.csv"}})
    events.sort(key=lambda e: e["t_us"])
    mirror = []
    for r in csv_rows("*_mirror_ctl.csv"):
        t = rel(r["ts_us"])
        if 0 <= t <= s_end:
            mirror.append((t, int(r["response_us"]), int(r["late"])))
    mirror_ds = downsample(mirror, lambda r: r[2], 1) if mirror else []

    # counts in fixed windows from the candidate start (both arms comparable)
    st = [e["t_us"] for e in events if e["type"] == "START" and e["detail"].get("phase") != "done"]
    cs = st[0] if st else None
    con = [e["t_us"] for e in events if e["type"] == "CONTAIN"]
    dec = [e["t_us"] for e in events if e["type"] == "DECISION" and e["detail"].get("name") in ("rollback", "promote", "reject")]
    last_t = lka[-1][0] if lka else 0
    def cnt(a, b):
        w = [x for x in lka if a <= x[0] < b]
        # window_s: the window's real length, cut at the end of the harness record
        return {"cycles": len(w), "late": sum(x[2] for x in w), "warn": sum(x[3] for x in w),
                "window_s": round((min(b, last_t) - a) / 1e6, 2)}
    extra = {}
    if cs is not None:
        extra["from_candidate_start_20s"] = cnt(cs, cs + 20_000_000)
        if dec:
            extra["candidate_start_to_decision"] = cnt(cs, dec[0])
        if con:
            extra["after_contain"] = cnt(con[0], 10**15)
            extra["after_contain_2s"] = cnt(con[0], con[0] + 2_000_000)

    # journal tail: the records as the core emitted them (trace AC ... J lines)
    tail = []
    trf = glob.glob(os.path.join(raw, "*.trace"))
    if trf:
        for l in open(trf[0]):
            m = re.match(r"AC \d+ \d+ J rec=(\d+) tx=\d+ type=(\w+) (.*)", l.strip())
            if m and m.group(2) != "NOTE":
                tail.append({"seq": int(m.group(1)), "type": m.group(2), "text": m.group(3)})
    tail = tail[-14:]

    man = json.load(open(os.path.join(raw, "manifest.json")))
    cand = json.load(open(os.path.join(raw, "cand.json")))
    args = cand["config"].get("args", [])
    period = args[args.index("--worker-period-us") + 1] if "--worker-period-us" in args else "none"
    digest = "sha256:" + runj["package_sha256"]
    mk_in = "|".join([f"prev=1.4.0:{runj['previous']['id_before']}", digest, f"cpu={runj['placement_cpu']}", f"period_us={period}",
                      f"plant_params={runj['a8_params_sha256']}", f"manifest_update={man['update_id']}"])
    pre = runj["preconditions"]
    thermal = 0 if pre["throttle_check_exit"] == 0 else None
    sim = ["route_switch"]
    if any(e["detail"].get("simulated") == "1" and e["type"] == "PROMOTE" for e in events):
        sim.append("remove_previous")
    out = {"schema": "ballast-replay/1",
           "run": {"run_id": rid, "scenario": runj["scenario"], "policy": runj["policy"], "candidate": man["version"]["to"],
                   "previous": man["version"]["from"], "placement_cpu": runj["placement_cpu"], "candidate_digest": digest,
                   "match_key": hashlib.sha256(mk_in.encode()).hexdigest(), "boot_id": runj["boot_id"], "evidence": "E-Q",
                   "simulated": sim,
                   "preconditions": {"ac_online": int(pre["power"].get("ac_online", 0)), "power_profile": pre["power_profile"],
                                     "no_turbo": int(pre["turbo"].get("no_turbo", 0)),
                                     "timing_ready": pre["timing_ready_before"] == "TIMING-READY" and pre["timing_ready_after"] == "TIMING-READY",
                                     "thermal_throttle_delta": thermal},
                   "started_wall": runj.get("started_wall", ""), "note": "live run on QNX 8.0.5 in QEMU x86_64 (emulated); route switching simulated (no proxy)",
                   "worker_period_us": int(period) if period.isdigit() else None,
                   "road": {"bend_start_m": vp["bend_start_m"], "bend_kappa_per_m": vp["bend_kappa_per_m"], "departure_m": vp["departure_m"],
                            "v_mps": vp["v_mps"], "source": "config/functions.json"},
                   "plant_aux": {"s": [r[4] for r in plant_ds], "e_psi": [r[5] for r in plant_ds]},
                   "series_window_us": [0, s_end if s_end < 10**15 else None], "counts_note": "lka_cycles/late/warn cover series_window_us; full_run covers the whole harness record after the supervisor start",
                   "previous_container_unchanged": runj["previous"]["id_before"] == runj["previous"]["id_after"],
                   "policy_values": {"hold_down_s": man["policy"]["hold_down_s"], "rollback_window_s": man["policy"]["rollback_window_s"],
                                     "source": "the run's manifest"},
                   "manifest_override": runj.get("manifest_override"),
                   "ham": ham_info(raw) if runj.get("kill_in_validate") else None,
                   "tags": ["resmgr_reader"] if runj.get("resmgr_reader") else [],
                   "resmgr_reader": reader_info(raw) if runj.get("resmgr_reader") else None,
                   "count_windows": {"from_candidate_start_20s": "actuator_gw.csv rows (one per lka_steer cycle) with t in [candidate START, START + 20 s)",
                                     "candidate_start_to_decision": "rows in [candidate START, first promote/rollback/reject DECISION)",
                                     "after_contain": "rows from CONTAIN to the end of the harness record",
                                     "after_contain_2s": "rows in [CONTAIN, CONTAIN + 2 s)"}},
           "events": events,
           "series": {"lka": {"t_us": [r[0] for r in lka_ds], "e2e_us": [r[1] for r in lka_ds], "warn_us": WARN, "deadline_us": DEADLINE},
                      "plant": {"t_us": [r[0] for r in plant_ds], "e_y": [r[1] for r in plant_ds], "tlc_ms": [r[2] for r in plant_ds],
                                "delta": [r[3] for r in plant_ds]},
                      "mirror": {"t_us": [r[0] for r in mirror_ds], "e2e_us": [r[1] for r in mirror_ds]}},
           "counts": {"lka_cycles": cyc, "lka_late": late, "lka_warn": warn, "full_run": full, **extra},
           "journal_tail": tail}
    os.makedirs(os.path.dirname(outp) or ".", exist_ok=True)
    json.dump(out, open(outp, "w"), indent=1)
    fin = [e["type"] for e in events if e["type"] in ("COMMITTED", "ROLLED_BACK", "REJECTED")]
    print(f"{rid}: policy={runj['policy']} final={fin[-1] if fin else 'none(' + [e['detail'].get('to') for e in events if e['type'] in EV_STATES or e['type']=='DECISION'][-1:].__str__() + ')'} "
          f"cycles={cyc} late={late} warn={warn} {json.dumps(extra)} match_key={out['run']['match_key'][:12]}")


def reader_info(raw):
    """E1: the on-target /dev/ballast/status reader (ballastctl poll 10 Hz): reads, failures, read latency."""
    f = os.path.join(raw, "reader.txt")
    if not os.path.exists(f):
        return {"source": "reader.txt", "missing": True}
    rows = [l.split() for l in open(f) if l[:1].isdigit()]
    ok = sorted(int(r[1]) for r in rows if r[2] != "-1")
    states = []
    for r in rows:
        if r[2] != "-1" and (not states or states[-1] != r[3]):
            states.append(r[3])
    pct = lambda q: ok[min(len(ok) - 1, max(0, -(-len(ok) * q // 100) - 1))] if ok else None  # nearest rank
    return {"source": "reader.txt (ballastctl poll 10 1/s on the target, SCHED_OTHER default priority)", "reads": len(rows),
            "reads_ok": len(ok), "reads_absent": len(rows) - len(ok), "read_us_p50": pct(50), "read_us_p99": pct(99),
            "read_us_max": ok[-1] if ok else None, "states_seen": states}


def ham_info(raw):
    """R4: what ham_launch printed (condition, detach reason) and how often the supervisor process started."""
    f = os.path.join(raw, "ham.txt")
    out = {"source": "ham.txt (ham_launch output), *.ballastd.log PROCESS lines"}
    if os.path.exists(f):
        for l in open(f):
            if l.startswith("ham=attached"):
                out["condition"] = kv(l).get("condition")
            if l.startswith("ham=detach"):
                out["detach_why"] = kv(l).get("why")
    lg = glob.glob(os.path.join(raw, "*.ballastd.log"))
    out["supervisor_process_starts"] = sum(1 for l in open(lg[0]) if " ev=PROCESS " in l) if lg else None
    return out


if __name__ == "__main__":
    main()
