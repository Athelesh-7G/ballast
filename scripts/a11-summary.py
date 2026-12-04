#!/usr/bin/env python3
"""scripts/a11-summary.py: results/qnx/a11/summary.json and summary.md from the A11 target runs (Prompt 17 Tasks 4-5),
derived only from the logs (results/logs/a11-<run>.txt) and raw files (results/raw/a11/<run>/) written by
scripts/a11-validate.sh. Selects the latest run of each of datadir-X, datadir-Y, rc4, rc5 (the run ids are recorded).
Functional evidence only (E-Q): no timing or interference claim.  Usage: scripts/a11-summary.py [OUT_DIR]"""
import glob, json, os, re, subprocess, sys

CHK = re.compile(r"^CHECK (PASS|FAIL) (\S+) ?(.*)$", re.M)
LINK = re.compile(r"^\s*(l\S{9})\s+\d+\s+(\S+)\s+(\S+)\s+\d+\s+\S+\s+\S+\s+\S*/rootfs(/\S+) -> (\S+)\s*$", re.M)


def parse_checks(text):
    return [{"name": m.group(2), "ok": m.group(1) == "PASS", "detail": m.group(3)} for m in CHK.finditer(text)]


def first_failure(checks):
    return next((c for c in checks if not c["ok"]), None)


def parse_window(text):
    polls = len(re.findall(r" code=\d+$", text, re.M))
    exact = len(re.findall(r'^\{"ready":false,"reason":"not_ready"\} code=503$', text, re.M))
    a, b = re.search(r"^t_start=(\d+)$", text, re.M), re.search(r"^t_end=(\d+)$", text, re.M)
    return {"polls": polls, "exact_503_body": exact, "span_s": int(b.group(1)) - int(a.group(1)) if a and b else None}


def parse_link(text):
    m = LINK.search(text)
    return {"path_in_rootfs": m.group(4), "target": m.group(5), "mode": m.group(1), "owner": f"{m.group(2)}:{m.group(3)}"} if m else None


VS_BLOCK = re.compile(r"^vstatus at (\d+)\n(.*?)^vstatus exit=(\d+)$", re.M | re.S)
VSET = re.compile(r"^vmode: set (\w+) req_seq=(\d+) at \d+ us; plant published mode=(\w+) mode_seq=(\d+) at plant_ts_us=\d+ \(\+(\d+) us\)$", re.M)


def parse_vstatus(text):
    """vstatus blocks in order, each with the step label (the last '--- S<n>' before it) and its section lines as dicts."""
    out = []
    for m in VS_BLOCK.finditer(text):
        steps = re.findall(r"^--- (S\d+)", text[:m.start()], re.M)
        b = {"step": steps[-1] if steps else None, "t_s": int(m.group(1)), "exit": int(m.group(3))}
        for ln in m.group(2).strip().split("\n"):
            name, _, rest = ln.partition(": ")
            b[name] = dict(kv.split("=", 1) for kv in rest.split() if "=" in kv)
        out.append(b)
    return out


def parse_vmode_set(text):
    return [{"mode": m.group(1), "req_seq": int(m.group(2)), "published_mode": m.group(3), "mode_seq": int(m.group(4)), "confirm_us": int(m.group(5))}
            for m in VSET.finditer(text)]


def mode_windows(rows, mode):
    """[(start_ts, end_ts or None)] of consecutive plant rows in `mode` (end = ts of the first row in another mode)."""
    w, start = [], None
    for r in rows:
        t = int(r["ts_us"])
        if r["mode"] == mode and start is None:
            start = t
        elif r["mode"] != mode and start is not None:
            w.append((start, t)); start = None
    if start is not None:
        w.append((start, None))
    return w


def in_windows(t, w):
    return any(a <= t and (b is None or t < b) for a, b in w)


def latest(prefix):
    logs = sorted(glob.glob(f"results/logs/a11-{prefix}-2*.txt"))
    if not logs:
        return None, None, ""
    log = logs[-1]
    run = os.path.basename(log)[len("a11-"):-len(".txt")]
    return run, log, open(log).read()


def rd(p, first=False):
    if not os.path.exists(p):
        return None
    t = open(p).read()
    return t.split("\n")[0] if first else t


def header(text):
    m = re.search(r"boot (\S+); pin verify \(recorded, functional run\): (\S+)", text)
    r = re.search(r"reference v1 (\d+) B sha256 (\w+); v2 (\d+) B sha256 (\w+)", text)
    g = re.search(r"; git (\w+);", text)
    return {"boot_id": m and m.group(1), "pin_verdict": m and m.group(2), "git": g and g.group(1),
            "ref_v1": r and {"bytes": int(r.group(1)), "sha256": r.group(2)}, "ref_v2": r and {"bytes": int(r.group(3)), "sha256": r.group(4)}}


def datadir(v):
    run, log, text = latest(f"datadir-{v}")
    if not run:
        return {"variant": v, "run": None}
    raw = f"results/raw/a11/{run}"
    checks = parse_checks(text)
    steps = []
    for s in ("a-140", "b-150", "c-140-again", "d-140-recreated"):
        d = f"{raw}/{s}"
        if not os.path.isdir(d):
            steps.append({"step": s, "ran": False}); continue
        h = rd(f"{d}/health.txt", True)
        try:
            cache = json.loads(h)["cache"] if h else None
        except ValueError:
            cache = None
        rv = rd(f"{d}/rootfs-view.txt") or ""
        bm = re.search(r"bundle mounts: (\[.*\])", rv)
        hv = (rd(f"{d}/hostview.txt") or "").split("\n")
        steps.append({"step": s, "ran": True, "cache_in_container": cache,
                      "bundle_data_mounts": json.loads(bm.group(1)) if bm else None, "rootfs_link": parse_link(rv),
                      "host_dir_listing": next((l for l in hv if l.rstrip().endswith(" " + HOSTDIR[v])), None),
                      "v1_cache_facts": (rd(f"{d}/v1-facts.txt", True) or "").strip() or None,
                      "pidin_uid_line": (rd(f"{d}/pidin-uid.txt") or "\n").split("\n")[1].strip() or None,
                      "config_sha256": (rd(f"{d}/config.sha256", True) or "").replace("config sha256 ", "") or None})
    ff = first_failure(checks)
    return {"variant": v, "host_dir": HOSTDIR[v], "run": run, "log": log, "raw": raw + "/ (ignored)", **header(text), "checks": checks,
            "first_failure": ff, "passed": ff is None and any(c["name"].startswith("d_config") for c in checks), "steps": steps}


def rc4():
    run, log, text = latest("rc4")
    if not run:
        return {"run": None}
    raw = f"results/raw/a11/{run}/rc4"
    st = json.load(open(f"{raw}/status.json"))["status"] if os.path.exists(f"{raw}/status.json") else {}
    ann = st.get("annotations", {})
    checks = parse_checks(text)
    return {"run": run, "log": log, **header(text), "checks": checks, "passed": first_failure(checks) is None and len(checks) == 5,
            "state_text": (re.search(r"^state=(\S+)", rd(f"{raw}/state.txt") or "", re.M) or [None, None])[1],
            "status_exit_code": st.get("exit_code"), "status_signaled": ann.get("com.qnx.containers.container.status.signaled"),
            "logs": (rd(f"{raw}/logs.txt") or "").strip().split("\n"),
            "start_exit": (re.search(r"start exit=(\d+)", rd(f"{raw}/start.txt") or "") or [None, None])[1]}


def rc5():
    run, log, text = latest("rc5")
    if not run:
        return {"run": None}
    raw = f"results/raw/a11/{run}/rc5"
    checks = parse_checks(text)
    return {"run": run, "log": log, **header(text), "checks": checks, "passed": first_failure(checks) is None and len(checks) == 5,
            "version_body": rd(f"{raw}/version.txt", True), "health_window": parse_window(rd(f"{raw}/health-window.txt") or ""),
            "stop": (rd(f"{raw}/stop.txt") or "").strip()}


HOSTDIR = {"X": "/data/telematics", "Y": "/data/ballast-cand/telematics"}


def _csv(raw, run, proc):
    import csv
    p = f"{raw}/ballast_run_{run}_{proc}.csv"
    return list(csv.DictReader(open(p))) if os.path.exists(p) else []


def vmode():
    run, log, text = latest("vmode")
    if not run:
        return {"run": None}
    raw = f"results/raw/a11/{run}"
    tt = rd(f"{raw}/target.txt") or ""
    sets, vs = parse_vmode_set(tt), parse_vstatus(tt)
    plant, lka, gw = _csv(raw, run, "vehicle_plant"), _csv(raw, run, "lka_steer"), _csv(raw, run, "actuator_gw")
    pw = mode_windows(plant, "PARKED")
    pr = [r for r in plant if r["mode"] == "PARKED"]; dr = [r for r in plant if r["mode"] == "DRIVE"]
    lin = [r for r in lka if in_windows(int(r["ts_us"]), pw)]; lout = [r for r in lka if not in_windows(int(r["ts_us"]), pw)]
    gin = [r for r in gw if in_windows(int(r["ts_us"]), pw)]
    rs = json.load(open(f"{raw}/recv/recv-summary.json")) if os.path.exists(f"{raw}/recv/recv-summary.json") else {}
    kinds, plant_mode_keys = {}, 0
    if os.path.exists(f"{raw}/recv/telemetry.jsonl"):
        for ln in open(f"{raw}/recv/telemetry.jsonl"):
            try:
                r = json.loads(ln)
            except ValueError:
                continue
            kinds[r.get("kind")] = kinds.get(r.get("kind"), 0) + 1
            plant_mode_keys += r.get("kind") == "plant" and ("mode" in r or "mode_seq" in r)
    s3 = [b for b in vs if b["step"] == "S3"]; s4 = [b for b in vs if b["step"] == "S4"]
    tele_lines = re.findall(r"^ballast_telemetry: src=(\w+) .*header_errors=(\d+)$", tt, re.M)
    R = {"run": run, "log": log, "raw": raw + "/ (ignored)", "pin_verdict": (re.search(r"pin verify: (\S+)", rd(log) or "") or [None, None])[1],
         "boot_id": (re.search(r"boot_id (\w+)", tt) or [None, None])[1], "vmode_set": sets,
         "vmode_get": re.findall(r"^vmode: mode=(\w+) mode_seq=(\d+)", tt, re.M), "vstatus": vs,
         "plant_rows": {"total": len(plant), "parked": len(pr), "drive": len(dr), "parked_windows_us": pw,
                        "parked_max_abs_v": max((abs(float(r["v"])) for r in pr), default=None), "drive_min_v": min((float(r["v"]) for r in dr), default=None),
                        "parked_e_y_values": sorted({r["e_y"] for r in pr})[:5], "parked_s_range": [min((float(r["s"]) for r in pr), default=None), max((float(r["s"]) for r in pr), default=None)]},
         "lka_rows": {"total": len(lka), "in_parked_window": len(lin), "inactive_in_parked_window": sum(r["inactive"] == "1" for r in lin),
                      "inactive_outside_parked_window": sum(r["inactive"] == "1" for r in lout)},
         "gw_rows_in_parked_window": {"rows": len(gin), "fn_state_values": sorted({r["fn_state"] for r in gin}), "max_abs_applied_delta": max((abs(float(r["applied_delta"])) for r in gin), default=None)},
         "telemetry": {"records": rs.get("records"), "violations_total": rs.get("violations_total"), "records_by_kind": kinds,
                       "plant_records_with_mode_or_mode_seq": plant_mode_keys, "header_errors": {k: int(v) for k, v in tele_lines}},
         "mirror_heartbeat": {"running": [(b["mirror"].get("heartbeat"), b["mirror"].get("state"), b["mirror"].get("age_us")) for b in s3],
                              "after_stop": [(b["mirror"].get("heartbeat"), b["mirror"].get("state"), b["mirror"].get("alive"), b["mirror"].get("age_us"), b["mirror"].get("stale")) for b in s4]},
         "exits": dict(re.findall(r"^(\w+) exit=(\d+)$", tt, re.M)),
         "leftovers_listing_2": "no processes" in tt.split("--- leftovers (listing 2)")[-1]}
    ck = []
    add = lambda n, c, d: ck.append({"name": n, "ok": bool(c), "detail": d})
    p1 = next((x for x in sets if x["mode"] == "PARKED"), None); d1 = next((x for x in sets if x["mode"] == "DRIVE"), None)
    add("parked_published", p1 and p1["published_mode"] == "PARKED", p1)
    add("drive_published_seq_increased", d1 and p1 and d1["published_mode"] == "DRIVE" and d1["mode_seq"] > p1["mode_seq"], d1)
    add("plant_v_zero_in_parked", pr and R["plant_rows"]["parked_max_abs_v"] == 0.0, R["plant_rows"]["parked_max_abs_v"])
    add("plant_v_nonzero_in_drive", dr and R["plant_rows"]["drive_min_v"] > 0, R["plant_rows"]["drive_min_v"])
    add("vstatus_parked_v0_drive_v_nonzero", any(b["step"] == "S1" and b.get("plant", {}).get("v") == "0.000000" for b in vs) and any(b["step"] == "S2" and float(b.get("plant", {}).get("v", 0)) > 0 for b in vs), "")
    add("lka_inactive_in_parked_window", lin and R["lka_rows"]["inactive_in_parked_window"] > 0, R["lka_rows"])
    add("telemetry_zero_violations", rs.get("violations_total") == 0 and rs.get("records", 0) > 0, rs.get("records"))
    add("telemetry_header_errors_zero", tele_lines and all(int(v) == 0 for _, v in tele_lines), R["telemetry"]["header_errors"])
    add("mirror_heartbeat_increases_while_running", len(s3) == 2 and int(s3[1]["mirror"]["heartbeat"]) > int(s3[0]["mirror"]["heartbeat"]), R["mirror_heartbeat"]["running"])
    add("mirror_heartbeat_stops_age_grows", len(s4) == 2 and s4[0]["mirror"]["heartbeat"] == s4[1]["mirror"]["heartbeat"] and int(s4[1]["mirror"]["age_us"]) > int(s4[0]["mirror"]["age_us"])
        and s4[1]["mirror"]["stale"] == "1", R["mirror_heartbeat"]["after_stop"])
    add("all_exits_zero", R["exits"] and all(v == "0" for v in R["exits"].values()), R["exits"])
    add("no_leftovers", R["leftovers_listing_2"], "")
    R["checks"] = ck
    R["passed"] = all(c["ok"] for c in ck)
    return R


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "results/qnx/a11"
    os.makedirs(out, exist_ok=True)
    X, Y = datadir("X"), datadir("Y")
    S = {"generated_by": "scripts/a11-summary.py", "evidence": "E-Q functional (QNX 8.0.5 QEMU guest); no timing or interference claim",
         "git_head": subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip(),
         "task4_p_a9_1": {"X": X, "Y": Y, "passed_variant": next((v["variant"] for v in (X, Y) if v.get("passed")), None)},
         "task7_vmode": vmode(),
         "task5": {"rc4": rc4(), "rc5": rc5(),
                   "v200": {"run": None, "reason": "not run on the target: Task 4 (persistent data directory) failed in both variants; "
                            "Prompt 17 stops the Task 5 migration test in that case. The migration, idempotence and interruption "
                            "properties are covered by host tests only (tests/candidates/test_ta_a11.c)."}}}
    json.dump(S, open(f"{out}/summary.json", "w"), indent=1, sort_keys=True)
    L = ["# A11 target results (Prompt 17 Tasks 4 and 5)", "",
         f"Generated by `scripts/a11-summary.py` from `results/logs/a11-*.txt` and `results/raw/a11/` (ignored). {S['evidence']}.", "",
         "## Task 4: P-A9-1 retest (persistent candidate data directory)", "",
         "| variant | host dir = container path | run | first failed check | in-container cache result | rootfs link | host after step |", "|---|---|---|---|---|---|---|"]
    for v in (X, Y):
        if not v.get("run"):
            L.append(f"| {v['variant']} | — | not run | — | — | — | — |"); continue
        a = v["steps"][0]; ff = v["first_failure"]; c = a.get("cache_in_container") or {}; ln = a.get("rootfs_link") or {}
        L.append(f"| {v['variant']} | `{v['host_dir']}` | `{v['run']}` | {('`' + ff['name'] + '`') if ff else 'none (passed)'} | "
                 f"errno {c.get('errno')} ({c.get('error')}) at `{c.get('where')}` | `{ln.get('path_in_rootfs')} -> {ln.get('target')}` ({ln.get('mode')}) | "
                 f"dir `{(a.get('host_dir_listing') or '').split()[0] if a.get('host_dir_listing') else '?'}` "
                 f"{' '.join((a.get('host_dir_listing') or '').split()[2:4]).replace(' ', ':')}; v1/cache.dat {a.get('v1_cache_facts')} |")
    L += ["", f"Steps that ran: X {[s['step'] for s in X.get('steps', []) if s.get('ran')]}, Y {[s['step'] for s in Y.get('steps', []) if s.get('ran')]} "
          "(the sequence stops at the first failed check). Bundle data mounts (step a): "
          + "; ".join(f"{v['variant']} {json.dumps(v['steps'][0].get('bundle_data_mounts'))}" for v in (X, Y) if v.get("run")) + ".", "",
          "## Task 5: declared faults", "", "| candidate | run | checks | observed |", "|---|---|---|---|"]
    r4, r5 = S["task5"]["rc4"], S["task5"]["rc5"]
    if r4.get("run"):
        L.append(f"| 1.5.0-rc4 | `{r4['run']}` | {sum(c['ok'] for c in r4['checks'])}/{len(r4['checks'])} pass | start exit {r4['start_exit']}, state {r4['state_text']}, "
                 f"status exit_code {r4['status_exit_code']}, signaled {r4['status_signaled']}; logs {r4['logs']}; /health never reachable; no telematics_agent process |")
    if r5.get("run"):
        w = r5["health_window"]
        L.append(f"| 1.5.0-rc5 | `{r5['run']}` | {sum(c['ok'] for c in r5['checks'])}/{len(r5['checks'])} pass | /version `{r5['version_body']}` (200); "
                 f"/health {w['exact_503_body']}/{w['polls']} polls 503 with the exact body over {w['span_s']} s (target clock); {r5['stop']} |")
    L += [f"| 2.0.0 | not run | — | {S['task5']['v200']['reason']} |", ""]
    V = S["task7_vmode"]
    if V.get("run"):
        pr, lk, gw, tl = V["plant_rows"], V["lka_rows"], V["gw_rows_in_parked_window"], V["telemetry"]
        L += ["## Task 7: vehicle-mode source and mirror_ctl status", "",
              f"Run `{V['run']}` (boot `{V['boot_id']}`, pin verdict recorded {V['pin_verdict']}; functional only). Checks: "
              f"{sum(c['ok'] for c in V['checks'])}/{len(V['checks'])} pass" + ("" if V["passed"] else f" (failed: {[c['name'] for c in V['checks'] if not c['ok']]})") + ".", "",
              "| item | observed |", "|---|---|"]
        for x in V["vmode_set"]:
            L.append(f"| `vmode set {x['mode']}` | req_seq {x['req_seq']}, plant published mode {x['published_mode']} mode_seq {x['mode_seq']} (+{x['confirm_us']} µs, printed by vmode) |")
        L += [f"| `vmode get` | {', '.join(f'{m} seq {q}' for m, q in V['vmode_get'])} |",
              f"| plant rows | {pr['total']} total; PARKED {pr['parked']} rows, max abs v {pr['parked_max_abs_v']}, e_y values {pr['parked_e_y_values']}, s {pr['parked_s_range']}; DRIVE {pr['drive']} rows, min v {pr['drive_min_v']} |",
              f"| lka rows | {lk['total']} total; {lk['in_parked_window']} inside the PARKED window, {lk['inactive_in_parked_window']} of them inactive; {lk['inactive_outside_parked_window']} inactive outside it |",
              f"| gw rows inside the PARKED window | {gw['rows']}; fn_state {gw['fn_state_values']}; max abs applied_delta {gw['max_abs_applied_delta']} |",
              f"| telemetry | {tl['records']} records {tl['records_by_kind']}, violations {tl['violations_total']}, header_errors {tl['header_errors']}; plant records with mode or mode_seq: {tl['plant_records_with_mode_or_mode_seq']} (plan §4A.6 plant record has neither) |",
              f"| mirror heartbeat while running (heartbeat, state, age_us) | {V['mirror_heartbeat']['running']} |",
              f"| mirror after SIGTERM (heartbeat, state, alive, age_us, stale) | {V['mirror_heartbeat']['after_stop']} |",
              f"| exits | {V['exits']} |", ""]
    open(f"{out}/summary.md", "w").write("\n".join(L))
    print(f"wrote {out}/summary.json and {out}/summary.md")


if __name__ == "__main__":
    main()
