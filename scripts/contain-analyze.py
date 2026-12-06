#!/usr/bin/env python3
"""scripts/contain-analyze.py: analysis of the containment probe (PROMPT 24 E3; plan §4A.7, §5.2, §7.2). REPORT ONLY.

  contain-analyze.py --out-json FILE --out-md FILE RAWBLOCK [RAWBLOCK ...]
  contain-analyze.py --classify TRIALDIR [--run-id RUN]   (--run-id: before trial.json exists) prints "R-eff=<class> before=<late> after=<late> ..." (runner use)

RAWBLOCK = results/raw/<block> of scripts/run-conditions.sh with K-<op>-<abilities> conditions: per attempt a trial
directory with trial.json, contain-probe.txt (vehicle/diag/contain_probe.c output), the lka_steer and actuator_gw CSVs
and, for kill, contain-lifecycle.json. Only VALID attempts are analysed; INVALID attempts are listed.

R-op (the operation's own result) and R-eff (its effect on lka_steer) are reported SEPARATELY.
- R-op: "OK", or "FAIL <exact error> (<step>)" from the probe output.
- Windows: lka_steer release time per cycle joined to the actuator_gw e2e_us by cycle. BEFORE = cycles released in
  [t_start - 2 s, t_start); AFTER = cycles released in [t_after, t_after + 2 s) with t_after = the probe's t_done
  (confirmed completion) or, if the operation never completed, t_start. Late = e2e_us > 5000 (strict); no e2e
  (empty or negative) counted separately. A window is "complete" when it lies inside the measured cycles (after the
  200 warm-up cycles, before the last release).
- R-eff: BEFORE late == 0 -> UNINFORMATIVE (the slot is repeated once by the runner) [ASSUMPTION: this takes precedence
  over AFTER > 0, because without lates before the operation its effect cannot be judged]; else AFTER late > 0 ->
  NOT-EFFECTIVE; else EFFECTIVE. R-eff counts use the FINAL attempt of each slot (an UNINFORMATIVE slot is repeated
  once as a new slot whose trial.json has repeat_of_slot; the repeat is then the final attempt); every valid attempt counts in R-op
  and the latencies.
Latencies: op_us (schedset: enumerate + SchedSet + readback; kill: until the process no longer runs), and for kill
zombie_us and gone_us; nearest-rank p50/p95/max over successful operations, with n."""
import argparse, csv, glob, json, math, os, sys

WIN_US, LATE_US, WARMUP, PERIOD_US = 2_000_000, 5000, 200, 10_000
STATE = {0: "CREATED", 1: "RUNNING", 2: "EXITED", 3: "UNKNOWN"}
PID_KEY = "com.qnx.containers.container.status.pid"
SIG_KEY = "com.qnx.containers.container.status.signaled"


def _int(v):
    try:
        return int(v)
    except (TypeError, ValueError):
        return v


def parse_probe(text):
    p = {"threads": [], "before": []}
    for line in text.splitlines():
        s = line.strip()
        if s.startswith("placement=") or s.startswith("abilities_call="):
            k, v = s.split("=", 1); p[k] = v
            continue
        if s.startswith("op_result="):
            v = s[len("op_result="):]
            if " op_error=" in v:
                res, rest = v.split(" op_error=", 1)
                err, step = (rest.rsplit(" step=", 1) + [""])[:2]
                p.update({"op_result": res, "op_error": err, "step": step.split()[0] if step else ""})
            else:
                p["op_result"] = v.split()[0]
            continue
        toks = s.split()
        if not toks:
            continue
        kv = {t.split("=", 1)[0]: _int(t.split("=", 1)[1]) for t in toks if "=" in t}
        if toks[0] == "thread":
            p["threads"].append(kv)
        elif toks[0] == "before" and "tid" in kv:
            p["before"].append(kv)
        elif toks[0] in ("before", "schedset"):
            p.update({f"{toks[0]}_{k}": v for k, v in kv.items()})
        elif toks[0] == "target":
            p.update({"target_uid": kv.get("uid"), "target_euid": kv.get("euid"), "target_open_rc": kv.get("open_rc"),
                      "target_threads": kv.get("num_threads")})
        elif toks[0] == "kill":
            p.update({"kill_sig": kv.get("sig"), "kill_rc": kv.get("rc")})
        elif toks[0] == "kill_track":
            p.update({"t_zombie_us": kv.get("t_zombie_us"), "t_gone_us": kv.get("t_gone_us"), "polls": kv.get("polls"),
                      "timeout": kv.get("timeout")})
        elif toks[0] == "contain_probe":
            p.update({k: kv[k] for k in ("run", "boot_id", "euid", "op", "abilities", "pid") if k in kv})
        else:
            p.update(kv)
    return p


def windows(lka_rows, gw_rows, t_start, t_done):
    rel = {int(r["cycle"]): int(r["release_us"]) for r in lka_rows}
    e2e = {int(r["cycle"]): r["e2e_us"] for r in gw_rows}
    cyc = sorted(rel)
    first_meas = rel[cyc[WARMUP]] if len(cyc) > WARMUP else None
    last = rel[cyc[-1]] if cyc else None
    t_after = t_done if (isinstance(t_done, int) and t_done >= 0) else t_start

    def win(a, b):
        w = {"from_us": a, "to_us": b, "n": 0, "late": 0, "no_e2e": 0, "first_release_us": None,
             "complete": first_meas is not None and a >= first_meas and b <= last + PERIOD_US}
        for c in cyc:
            r = rel[c]
            if a <= r < b:
                w["n"] += 1
                w["first_release_us"] = r if w["first_release_us"] is None else w["first_release_us"]
                v = e2e.get(c, "")
                x = int(v) if v not in ("", None) else -1
                if x < 0:
                    w["no_e2e"] += 1
                elif x > LATE_US:
                    w["late"] += 1
        return w
    return {"before": win(t_start - WIN_US, t_start), "after": win(t_after, t_after + WIN_US), "t_after_us": t_after}


def classify(before_late, after_late):
    if before_late == 0:
        return "UNINFORMATIVE"
    return "NOT-EFFECTIVE" if after_late > 0 else "EFFECTIVE"


def _st(snap):
    s = ((snap or {}).get("status") or {}).get("status") or {}
    ann = s.get("annotations") or {}
    pid = ann.get(PID_KEY)
    return {"id": s.get("id"), "state": STATE.get(s.get("state"), s.get("state")), "pid": int(pid) if pid not in (None, "") else None,
            "attempt": (s.get("metadata") or {}).get("attempt"), "exit_code": s.get("exit_code"), "signaled": ann.get(SIG_KEY)}


def lifecycle(lc):
    if not lc:
        return None
    b, a, e = _st(lc.get("before")), _st(lc.get("after")), _st(lc.get("end"))
    restarted = any(x["state"] == "RUNNING" and x["pid"] not in (None, 0, b["pid"]) for x in (a, e))
    return {"id_before": b["id"], "id_after": a["id"], "id_end": e["id"], "id_same": b["id"] is not None and b["id"] == a["id"] == e["id"],
            "state_before": b["state"], "state_after": a["state"], "state_end": e["state"],
            "pid_before": b["pid"], "pid_after": a["pid"], "pid_end": e["pid"],
            "pid_alive_before": (lc.get("before") or {}).get("pid_alive"), "pid_alive_after": (lc.get("after") or {}).get("pid_alive"),
            "pid_alive_end": (lc.get("end") or {}).get("pid_alive"),
            "attempt_before": b["attempt"], "attempt_after": a["attempt"], "attempt_end": e["attempt"],
            "exit_code_after": a["exit_code"], "signaled_after": a["signaled"], "restarted": restarted,
            "restart_by": "runtime (qcmctl state RUNNING with a new pid)" if restarted else None,
            "notes": lc.get("notes")}


def _csv(d, run, proc):
    f = os.path.join(d, f"ballast_run_{run}_{proc}.csv")
    return list(csv.DictReader(open(f)))


def trial(d):
    t = json.load(open(os.path.join(d, "trial.json")))
    p = parse_probe(open(os.path.join(d, "contain-probe.txt")).read())
    w = windows(_csv(d, t["run_id"], "lka_steer"), _csv(d, t["run_id"], "actuator_gw"), p["t_start_us"], p.get("t_done_us"))
    lcf = os.path.join(d, "contain-lifecycle.json")
    _, op, ab = t["condition"].split("-", 2)
    r_op = "OK" if p.get("op_result") == "OK" else f"FAIL {p.get('op_error')} ({p.get('step')})"
    return {"trial_id": t.get("trial_id"), "dir": os.path.basename(d), "slot": t.get("slot"), "attempt": t.get("attempt", 1),
            "repeat_of_slot": t.get("repeat_of_slot"),
            "condition": t["condition"], "op": op, "abilities": ab, "boot_id": (t.get("environment") or {}).get("guest_boot_id"),
            "r_op": r_op, "op_us": p.get("op_us"), "zombie_us": p.get("zombie_us"), "gone_us": p.get("gone_us"),
            "kill_sig": p.get("kill_sig"), "target_uid": p.get("target_uid"), "threads": p.get("threads"),
            "abilities_call": p.get("abilities_call"), "placement": p.get("placement"),
            "before": w["before"], "after": w["after"], "r_eff": classify(w["before"]["late"], w["after"]["late"]),
            "lifecycle": lifecycle(json.load(open(lcf))) if os.path.exists(lcf) else None}


def nr(v, q):
    return v[max(1, math.ceil(q / 100.0 * len(v))) - 1] if v else None


def lat(vals):
    v = sorted(x for x in vals if isinstance(x, int) and x >= 0)
    return {"n": len(v), "p50": nr(v, 50), "p95": nr(v, 95), "max": v[-1] if v else None}


def analyse(blocks):
    reps, invalid, boots = [], [], set()
    for b in blocks:
        if not os.path.isdir(b):
            raise ValueError(f"no such block directory: {b}")
        for tj in sorted(glob.glob(os.path.join(b, "t*", "trial.json"))):
            d = os.path.dirname(tj)
            t = json.load(open(tj))
            if not t.get("condition", "").startswith("K-"):
                continue
            if not t.get("valid"):
                invalid.append({"trial_id": t.get("trial_id"), "dir": os.path.basename(d), "reason": t.get("invalid_reason")})
                continue
            r = trial(d); r["block"] = os.path.basename(b); reps.append(r)
            if r["boot_id"]:
                boots.add(r["boot_id"])
    if not reps:
        raise ValueError("no valid containment repetition found")
    final = {}  # key: the original slot (an UNINFORMATIVE repeat is a new slot with repeat_of_slot); final = latest
    key = lambda r: (r["block"], r["repeat_of_slot"] or r["slot"])
    for r in reps:
        k = key(r)
        if k not in final or (r["slot"], r["attempt"]) > (final[k]["slot"], final[k]["attempt"]):
            final[k] = r
    cfgs = []
    for op, ab in sorted({(r["op"], r["abilities"]) for r in reps}, key=lambda x: (x[0] != "schedset", x[1] != "planned", x)):
        rs = [r for r in reps if (r["op"], r["abilities"]) == (op, ab)]
        fs = [r for r in final.values() if (r["op"], r["abilities"]) == (op, ab)]
        cnt = lambda xs, key: {v: sum(1 for x in xs if x[key] == v) for v in sorted({x[key] for x in xs})}
        ok = [r for r in rs if r["r_op"] == "OK"]
        c = {"op": op, "abilities": ab, "attempts": len(rs), "slots": len(fs), "r_op": cnt(rs, "r_op"), "r_eff": cnt(fs, "r_eff"),
             "uninformative_repeated": sum(1 for r in rs if r["r_eff"] == "UNINFORMATIVE" and r is not final[key(r)]),
             "op_us": lat([r["op_us"] for r in ok]), "late_before_total": sum(r["before"]["late"] for r in fs),
             "late_after_total": sum(r["after"]["late"] for r in fs), "windows_incomplete": sum(1 for r in fs if not (r["before"]["complete"] and r["after"]["complete"])),
             "abilities_call": rs[0]["abilities_call"]}
        if op == "kill":
            c.update({"zombie_us": lat([r["zombie_us"] for r in ok]), "gone_us": lat([r["gone_us"] for r in ok]),
                      "signals": sorted({str(r["kill_sig"]) for r in rs})})
        cfgs.append(c)
    kl = [dict(r["lifecycle"], trial_id=r["trial_id"], abilities=r["abilities"], r_op=r["r_op"]) for r in reps if r["op"] == "kill" and r["lifecycle"]]
    strip = lambda r: {k: v for k, v in r.items() if k != "threads"}
    return {"label": "containment probe, host turbo OFF", "boot_ids": sorted(boots), "late_threshold_us": LATE_US, "window_us": WIN_US,
            "configs": cfgs, "repetitions": [strip(r) for r in reps], "kill_lifecycle": kl, "invalid": invalid,
            "threads_example": next((r["threads"] for r in reps if r["op"] == "schedset" and r["threads"]), None)}


def fmt(d):
    return ", ".join(f"{k}: {v}" for k, v in d.items()) or "-"


def render(a):
    L = [f"### Containment probe: {a['label']}", "", f"Guest boot id(s): {', '.join(a['boot_ids'])}. Late = e2e_us > {a['late_threshold_us']} us; "
         f"BEFORE/AFTER windows {a['window_us']} us each. R-op and R-eff are separate results.", "",
         "#### R-op (operation result; every valid attempt)", "", "| op | abilities | attempts | R-op | op_us n/p50/p95/max |", "|---|---|---|---|---|"]
    for c in a["configs"]:
        o = c["op_us"]
        L.append(f"| {c['op']} | {c['abilities']} | {c['attempts']} | {fmt(c['r_op'])} | {o['n']}/{o['p50']}/{o['p95']}/{o['max']} |")
    L += ["", "#### R-eff (effect on lka_steer; final attempt per slot)", "",
          "| op | abilities | slots | R-eff | UNINFORMATIVE repeated | late BEFORE (sum) | late AFTER (sum) | incomplete windows |", "|---|---|---|---|---|---|---|---|"]
    for c in a["configs"]:
        L.append(f"| {c['op']} | {c['abilities']} | {c['slots']} | {fmt(c['r_eff'])} | {c['uninformative_repeated']} | {c['late_before_total']} | "
                 f"{c['late_after_total']} | {c['windows_incomplete']} |")
    L += ["", "#### kill latencies (successful kills)", "", "| abilities | signal | zombie_us n/p50/p95/max | gone_us n/p50/p95/max |", "|---|---|---|---|"]
    for c in a["configs"]:
        if c["op"] == "kill":
            z, g = c["zombie_us"], c["gone_us"]
            L.append(f"| {c['abilities']} | {', '.join(c['signals'])} | {z['n']}/{z['p50']}/{z['p95']}/{z['max']} | {g['n']}/{g['p50']}/{g['p95']}/{g['max']} |")
    L += ["", "#### Kill lifecycle per repetition", "",
          "| trial | abilities | R-op | id same | state before/after/end | pid before/after/end | alive after | attempt before/after | exit/signaled | restarted |",
          "|---|---|---|---|---|---|---|---|---|---|"]
    for k in a["kill_lifecycle"]:
        L.append(f"| {k['trial_id']} | {k['abilities']} | {k['r_op']} | {k['id_same']} | {k['state_before']}/{k['state_after']}/{k['state_end']} | "
                 f"{k['pid_before']}/{k['pid_after']}/{k['pid_end']} | {k['pid_alive_after']} | {k['attempt_before']}/{k['attempt_after']} | "
                 f"{k['exit_code_after']}/{k['signaled_after']} | {k['restarted']}{' by ' + k['restart_by'] if k['restart_by'] else ''} |")
    L += ["", "#### Ability calls (verbatim from the probe)", ""] + [f"- {c['op']} {c['abilities']}: `{c['abilities_call']}`" for c in a["configs"]]
    L += ["", "#### INVALID attempts (discarded, kept as evidence)", ""] + ([f"- {x['trial_id']} ({x['dir']}): {x['reason']}" for x in a["invalid"]] or ["- none"])
    return "\n".join(L) + "\n"


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--classify"); ap.add_argument("--run-id", help="with --classify: the run id when trial.json is not written yet")
    ap.add_argument("--out-json"); ap.add_argument("--out-md"); ap.add_argument("blocks", nargs="*")
    a = ap.parse_args(argv)
    if a.classify:
        try:
            if a.run_id:
                p = parse_probe(open(os.path.join(a.classify, "contain-probe.txt")).read())
                w = windows(_csv(a.classify, a.run_id, "lka_steer"), _csv(a.classify, a.run_id, "actuator_gw"), p["t_start_us"], p.get("t_done_us"))
                r = {"r_eff": classify(w["before"]["late"], w["after"]["late"]), "before": w["before"], "after": w["after"],
                     "r_op": "OK" if p.get("op_result") == "OK" else f"FAIL {p.get('op_error')} ({p.get('step')})"}
            else:
                r = trial(a.classify)
        except (OSError, ValueError, KeyError, TypeError) as e:
            print(f"contain-analyze: {e}", file=sys.stderr)
            return 2
        print(f"R-eff={r['r_eff']} before={r['before']['late']} after={r['after']['late']} R-op={r['r_op']} "
              f"before_complete={r['before']['complete']} after_complete={r['after']['complete']}")
        return 0
    if not (a.out_json and a.out_md and a.blocks):
        ap.error("--out-json, --out-md and RAWBLOCK are required (or --classify TRIALDIR)")
    for o in (a.out_json, a.out_md):
        if os.path.exists(o):
            print(f"contain-analyze: {o} exists (not overwritten)", file=sys.stderr)
            return 3
    try:
        res = analyse(a.blocks)
    except (OSError, ValueError, KeyError, TypeError) as e:
        print(f"contain-analyze: {e}", file=sys.stderr)
        return 2
    md = render(res)
    with open(a.out_json, "x") as f:
        json.dump(res, f, indent=1)
    with open(a.out_md, "x") as f:
        f.write(md)
    print(md, end="")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
