#!/usr/bin/env python3
"""scripts/a9-summary.py [RAW_RUN_DIR] [--out DIR]: A9 Task 9 summary generated from the outputs captured by
scripts/a9-validate.sh (results/raw/a9/<run>/<case>/). Default: the newest run. Writes results/qnx/a9/summary.json
and summary.md. Every value is parsed from the captured files; expectations are shown next to the observation as
OBSERVED matches/differs, never asserted. Functional only: no timing claim, no claim about lka_steer."""
import argparse, glob, hashlib, json, os, re, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "lib"))
import a9_parse as P  # noqa: E402

ap = argparse.ArgumentParser(); ap.add_argument("raw", nargs="?"); ap.add_argument("--out", default="results/qnx/a9"); a = ap.parse_args()
raw = a.raw or sorted(glob.glob("results/raw/a9/a9-*"))[-1]
INP = {}


def rd(p):
    full = os.path.join(raw, p)
    if not os.path.exists(full):
        return None
    INP[full] = hashlib.sha256(open(full, "rb").read()).hexdigest()
    return open(full).read()


cases = []
for d in sorted(os.listdir(raw)):
    if not os.path.isdir(os.path.join(raw, d)):
        continue
    c = {"case": d}
    res = rd(f"{d}/result.txt") or ""
    cfg = json.loads(rd(f"{d}/config.json") or "{}")
    cc = cfg.get("config", {})
    c["configured"] = {"image": cc.get("image", {}).get("image"), "cpu_affinity": cc.get("qnx", {}).get("resources", {}).get("cpu_affinity"),
                       "run_as_user": cc.get("qnx", {}).get("security_context", {}).get("run_as_user"), "command": cc.get("command"), "args": cc.get("args")}
    c["start"] = (rd(f"{d}/start.txt") or "").strip().splitlines()[-1:] or None
    c["state_after_start"] = (rd(f"{d}/state.txt") or "").strip()
    if "ran=1" not in res:
        c["result"] = res.strip(); c["create_text"] = rd(f"{d}/create.txt"); c["slog"] = rd(f"{d}/slog.txt")
        cases.append(c); continue
    h0, h0c = P.curl(rd(f"{d}/health-0.txt")); v, vc = P.curl(rd(f"{d}/version.txt")); _, nf = P.curl(rd(f"{d}/notfound.txt"))
    h20, h20c = P.curl(rd(f"{d}/health-20.txt"))
    hj = json.loads(h20) if h20c == 200 else None
    ids = dict(l.split("=", 1) for l in (rd(f"{d}/ids.txt") or "").replace(" ", "\n").splitlines() if "=" in l)
    th = P.threads(rd(f"{d}/pidin-threads.txt")); u = P.uid(rd(f"{d}/pidin-uid.txt"))
    st = rd(f"{d}/stop.txt") or ""
    pid = int(ids["pid"])
    status = json.loads(rd(f"{d}/ctr-status.json"))["status"]
    after = rd(f"{d}/after.txt") or ""
    hb, ha = rd(f"{d}/hostdata-before.txt"), rd(f"{d}/hostdata-after.txt")
    mask = c["configured"]["cpu_affinity"]
    w = (hj or {}).get("worker", {})
    c.update({
        "route": "native root on the target -> pod IP:18080 (curl), A7 N1 route",
        "pod_ip": ids.get("pod_ip"), "pid": pid,
        "a_http": {"health_code_at_start": h0c, "version_code": vc, "version_body": v, "unknown_path_code": nf, "health_code_20s": h20c},
        "b_inspection": {"uid": u["uid"] if u else None, "gid": u["gid"] if u else None, "threads": th,
                         "qcmctl_status_user_field": status.get("user")},
        "c_worker_self_reported": ({"class": w.get("class"), "periods": w.get("periods"), "overruns": w.get("overruns"),
                                    "busy_fraction_measured": w.get("busy_fraction_measured"), "busy_fraction_declared": w.get("busy_fraction_declared"),
                                    "busy_us": w.get("busy_us"), "period_us": w.get("period_us"), "policy": w.get("policy_name"), "prio": w.get("prio"),
                                    "runmask": w.get("runmask"), "setsched_rc": w.get("setsched_rc"), "uptime_s": hj.get("uptime_s")}
                                   if w.get("enabled") else {"enabled": False}),
        "d_selftest_prio70": (hj or {}).get("selftest_prio70"),
        "cache_in_container": (hj or {}).get("cache"),
        "e_stop": {"stop_exit": int(re.search(r"stop exit=(\d+)", st).group(1)), "state_after_stop": re.search(r"state_after_stop=(\S*)", st).group(1),
                   "pid_gone": P.pid_gone(rd(f"{d}/pid-after-stop.txt"), pid),
                   "containers_or_pods_with_prefix_after": [l for l in re.findall(r"^(ballast-a9-\S+)", after, re.M)],
                   "telematics_agent_processes_after": re.search(r"telematics_agent_processes='(.*?)'", after, re.S).group(1).strip()},
        "host_data_unchanged_by_case": hb == ha,
    })
    obs = {"uid_is_10": c["b_inspection"]["uid"] == 10,
           "all_threads_runmask_equals_configured_mask": bool(th) and all(t["runmask"] == mask and t["inherit_mask"] == mask for t in th),
           "worker_thread_fifo_60": (any(t["policy"] == "FIFO" and t["prio"] == 60 for t in th)) if w.get("enabled") else None,
           "selftest_prio70_EPERM": ((hj or {}).get("selftest_prio70") or {}).get("error") == "Operation not permitted",
           "process_gone_after_stop": c["e_stop"]["pid_gone"] and c["e_stop"]["telematics_agent_processes_after"] == ""}
    c["observed_vs_expected"] = obs
    cases.append(c)
log = sorted(glob.glob(f"results/logs/a9-validate-{os.path.basename(raw)}.txt"))
final_left = re.findall(r"-- a7 leftovers \(prefix ballast-a9-\): '(.*?)'", open(log[0]).read()) if log else []
o = {"generated_by": "scripts/a9-summary.py", "raw_run": os.path.basename(raw), "pin_verdict_recorded": (rd("pin-verdict.txt") or "").strip(),
     "class": "functional only (no timing, no lka_steer)", "cases": cases, "final_cleanup_leftovers": final_left, "inputs_sha256": INP}
os.makedirs(a.out, exist_ok=True)
with open(os.path.join(a.out, "summary.json"), "w") as f:
    json.dump(o, f, indent=1, sort_keys=True); f.write("\n")
M = lambda b: "—" if b is None else ("matches" if b else "DIFFERS")
L = ["# A9 telematics-agent candidates: functional validation (generated)", "",
     f"Generated by `scripts/a9-summary.py` from `results/raw/a9/{os.path.basename(raw)}/` (ignored; captured by `scripts/a9-validate.sh`). Class: {o['class']}. Pin verify recorded with the run: {o['pin_verdict_recorded']}. Route for /health and /version: native root process on the target to the pod IP, port 18080 (curl; the A7 N1 route).", "",
     "| case | image | mask | start | /health, /version, /nope | uid/gid (pidin) | threads: prio policy runmask/inherit | worker self-report at ~20 s (class self_reported) | FIFO 70 self-test | cache in container | stop → state, pid gone |",
     "|---|---|---|---|---|---|---|---|---|---|---|"]
for c in cases:
    if "a_http" not in c:
        L.append(f"| {c['case']} | {c['configured']['image']} | {c['configured']['cpu_affinity']} | {c['result']} | | | | | | | |"); continue
    h = c["a_http"]; b = c["b_inspection"]; w = c["c_worker_self_reported"]; s = c["d_selftest_prio70"] or {}; ch = c["cache_in_container"] or {}; e = c["e_stop"]
    ths = "; ".join(f"tid {t['tid']}: {t['prio']} {t['policy']} {t['runmask']}/{t['inherit_mask']}" for t in b["threads"])
    ws = (f"periods {w['periods']}, overruns {w['overruns']}, busy {w['busy_fraction_measured']} vs declared {w['busy_fraction_declared']} ({w['busy_us']}/{w['period_us']} µs), {w['policy']} {w['prio']}, runmask {w['runmask']}" if w.get("class") else "no worker")
    L.append(f"| {c['case']} | `{c['configured']['image']}` | {c['configured']['cpu_affinity']} | {' '.join(c['start'])} | {h['health_code_at_start']}, {h['version_code']} (`{h['version_body']}`), {h['unknown_path_code']} | {b['uid']}/{b['gid']} | {ths} | {ws} | rc {s.get('rc')} ({s.get('error')}) | errno {ch.get('errno')} ({ch.get('error')}) at `{ch.get('where')}` | stop exit {e['stop_exit']} → {e['state_after_stop']}, pid gone {e['pid_gone']} |")
L += ["", "Observed against the expectation (OBSERVED; not asserted):", "", "| case | uid 10 | runmask = configured mask (all threads, inherit too) | worker thread FIFO 60 | FIFO 70 refused with EPERM | process gone after stop | qcmctl status `user` field | host /data unchanged by the case |", "|---|---|---|---|---|---|---|---|"]
for c in cases:
    if "observed_vs_expected" not in c:
        continue
    x = c["observed_vs_expected"]
    L.append(f"| {c['case']} | {M(x['uid_is_10'])} | {M(x['all_threads_runmask_equals_configured_mask'])} | {M(x['worker_thread_fifo_60'])} | {M(x['selftest_prio70_EPERM'])} | {M(x['process_gone_after_stop'])} | `{json.dumps(c['b_inspection']['qcmctl_status_user_field'])}` | {c['host_data_unchanged_by_case']} |")
L += ["", f"Final cleanup: leftovers with the prefix `ballast-a9-`: `{final_left}`.", ""]
open(os.path.join(a.out, "summary.md"), "w").write("\n".join(L))
print(f"wrote {a.out}/summary.json and summary.md ({len(cases)} cases from {raw})")
