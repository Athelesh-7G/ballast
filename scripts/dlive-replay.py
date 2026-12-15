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
    return out[:n] if len(out) > n else out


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
    kill = os.path.join(raw, "kill.txt")
    if os.path.exists(kill):
        k = kv(open(kill).read().replace("\n", " "))
        if "killed_host_mono_us" in k:
            events.append({"t_us": rel(k["killed_host_mono_us"]), "type": "CRASH", "detail": {"signal": "SIGKILL"}, "seq": None})
    events.sort(key=lambda e: e["t_us"])

    def csv_rows(pat):
        f = glob.glob(os.path.join(raw, pat))
        return list(csv.DictReader(open(f[0]))) if f else []

    gw = csv_rows("*_actuator_gw.csv")
    lka = []
    for r in gw:
        t = rel(r["ts_us"])
        if t < 0:
            continue
        e2e = int(r["e2e_us"]) if r["fresh"] == "1" and int(r["e2e_us"]) >= 0 else None
        lka.append((t, e2e, int(r["late"]), int(e2e is not None and e2e > WARN)))
    cyc, late, warn = len(lka), sum(x[2] for x in lka), sum(x[3] for x in lka)
    lka_ds = downsample(lka, lambda r: r[2] or r[3], 1)
    plant = []
    for r in csv_rows("*_vehicle_plant.csv"):
        t = rel(r["ts_us"])
        if t >= 0:
            plant.append((t, float(r["e_y"]), float(r["tlc_ms"]), float(r["delta_applied"])))
    plant_ds = downsample(plant, lambda r: False, 1) if plant else []
    mirror = []
    for r in csv_rows("*_mirror_ctl.csv"):
        t = rel(r["ts_us"])
        if t >= 0:
            mirror.append((t, int(r["response_us"]), int(r["late"])))
    mirror_ds = downsample(mirror, lambda r: r[2], 1) if mirror else []

    # counts in fixed windows from the candidate start (both arms comparable)
    st = [e["t_us"] for e in events if e["type"] == "START" and e["detail"].get("phase") != "done"]
    cs = st[0] if st else None
    con = [e["t_us"] for e in events if e["type"] == "CONTAIN"]
    dec = [e["t_us"] for e in events if e["type"] == "DECISION" and e["detail"].get("name") in ("rollback", "promote", "reject")]
    def cnt(a, b):
        w = [x for x in lka if a <= x[0] < b]
        return {"cycles": len(w), "late": sum(x[2] for x in w), "warn": sum(x[3] for x in w)}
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
                   "previous_container_unchanged": runj["previous"]["id_before"] == runj["previous"]["id_after"]},
           "events": events,
           "series": {"lka": {"t_us": [r[0] for r in lka_ds], "e2e_us": [r[1] for r in lka_ds], "warn_us": WARN, "deadline_us": DEADLINE},
                      "plant": {"t_us": [r[0] for r in plant_ds], "e_y": [r[1] for r in plant_ds], "tlc_ms": [r[2] for r in plant_ds],
                                "delta": [r[3] for r in plant_ds]},
                      "mirror": {"t_us": [r[0] for r in mirror_ds], "e2e_us": [r[1] for r in mirror_ds]}},
           "counts": {"lka_cycles": cyc, "lka_late": late, "lka_warn": warn, **extra},
           "journal_tail": tail}
    os.makedirs(os.path.dirname(outp) or ".", exist_ok=True)
    json.dump(out, open(outp, "w"), indent=1)
    fin = [e["type"] for e in events if e["type"] in ("COMMITTED", "ROLLED_BACK", "REJECTED")]
    print(f"{rid}: policy={runj['policy']} final={fin[-1] if fin else 'none(' + [e['detail'].get('to') for e in events if e['type'] in EV_STATES or e['type']=='DECISION'][-1:].__str__() + ')'} "
          f"cycles={cyc} late={late} warn={warn} {json.dumps(extra)} match_key={out['run']['match_key'][:12]}")


if __name__ == "__main__":
    main()
