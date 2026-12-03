#!/usr/bin/env python3
"""scripts/host-idle-snapshot.py: one read-only snapshot of the host's idle-state counters (A8d Task 3).

Reads, for the given host CPUs (default 0-7), every cpuidle state's name, latency, residency, disable, usage and
time counters and scaling_cur_freq, plus every thermal zone's temperature, and appends ONE JSON line per call.
Called once at the start and once at the end of each run (no periodic sampling: a periodic sampler would itself
change the host's idle behaviour). It changes no host setting. Standard library only.

  scripts/host-idle-snapshot.py --out FILE [--label L] [--cpus 0-7] [--max-temp-c C] [--root DIR]
      exit 0; exit 3 if any readable thermal zone is at or above C (the line is still written)
  scripts/host-idle-snapshot.py --deep-flat FILE    compare the last two lines: exit 0 if the deep-state usage
      (states with latency > 0) of the listed CPUs did not increase, 1 if it did
  scripts/host-idle-snapshot.py --deep-rises FILE   the reverse check: exit 0 if it increased, 1 if not
Exit 2: usage error.
"""
import argparse
import datetime
import json
import os
import sys
import time


def _read(path):
    with open(path) as f:
        return f.read().strip()


def parse_cpus(text):
    out = []
    for part in text.split(","):
        if "-" in part:
            a, b = part.split("-", 1)
            if not (a.isdigit() and b.isdigit()) or int(a) > int(b):
                raise ValueError(f"bad cpu range {part!r}")
            out += range(int(a), int(b) + 1)
        elif part.isdigit():
            out.append(int(part))
        else:
            raise ValueError(f"bad cpu {part!r}")
    return out


def read_snapshot(root, cpus, label=""):
    errors = []
    snap = {"label": label, "wall": datetime.datetime.now().astimezone().isoformat(), "host_mono_ns": time.monotonic_ns(),
            "cpus": {}, "thermal": [], "errors": errors}
    for c in cpus:
        base = os.path.join(root, "sys/devices/system/cpu", f"cpu{c}")
        try:
            fq = int(_read(os.path.join(base, "cpufreq/scaling_cur_freq")))
        except (OSError, ValueError) as e:
            fq = None
            errors.append(f"cpu{c} scaling_cur_freq: {e}")
        states = []
        idle = os.path.join(base, "cpuidle")
        if not os.path.isdir(idle):
            errors.append(f"cpu{c}: no cpuidle directory")
        else:
            names = sorted((d for d in os.listdir(idle) if d.startswith("state") and d[5:].isdigit()), key=lambda d: int(d[5:]))
            for d in names:
                p = os.path.join(idle, d)
                try:
                    states.append({"state": d, "name": _read(os.path.join(p, "name")), "latency_us": int(_read(os.path.join(p, "latency"))),
                                   "residency_us": int(_read(os.path.join(p, "residency"))), "disable": int(_read(os.path.join(p, "disable"))),
                                   "usage": int(_read(os.path.join(p, "usage"))), "time_us": int(_read(os.path.join(p, "time")))})
                except (OSError, ValueError) as e:
                    errors.append(f"cpu{c} {d}: {e}")
        snap["cpus"][str(c)] = {"cur_freq_khz": fq, "states": states}
    tz = os.path.join(root, "sys/class/thermal")
    zones = sorted((d for d in os.listdir(tz) if d.startswith("thermal_zone") and d[12:].isdigit()), key=lambda d: int(d[12:])) if os.path.isdir(tz) else []
    for z in zones:
        p = os.path.join(tz, z)
        try:
            typ = _read(os.path.join(p, "type"))
        except OSError:
            typ = None
        try:
            t = int(_read(os.path.join(p, "temp")))
        except (OSError, ValueError) as e:
            t = None
            errors.append(f"{z} temp: {e}")
        snap["thermal"].append({"zone": z, "type": typ, "temp_mC": t})
    return snap


def max_temp_c(snap):
    t = [z["temp_mC"] for z in snap["thermal"] if z["temp_mC"] is not None]
    return max(t) / 1000.0 if t else None


def deep_state_names(cpu):
    """Deep states: latency > 0 (POLL, latency 0, is not an idle state of the hardware)."""
    return [s["name"] for s in cpu["states"] if s["latency_us"] > 0]


def deltas(a, b):
    """Per CPU and state name: usage and time_us increase from snapshot a to b. A counter that decreases is an error."""
    out = {}
    for c, cb in b["cpus"].items():
        ca = a["cpus"].get(c)
        if ca is None:
            continue
        sa = {s["name"]: s for s in ca["states"]}
        out[c] = {}
        for s in cb["states"]:
            if s["name"] not in sa:
                continue
            du, dt = s["usage"] - sa[s["name"]]["usage"], s["time_us"] - sa[s["name"]]["time_us"]
            if du < 0 or dt < 0:
                raise ValueError(f"cpu{c} {s['name']}: counter decreased (usage {du}, time {dt})")
            out[c][s["name"]] = {"usage": du, "time_us": dt, "latency_us": s["latency_us"]}
    return out


def deep_usage_increase(a, b, cpus):
    d = deltas(a, b)
    return sum(v["usage"] for c in cpus for v in d.get(str(c), {}).values() if v["latency_us"] > 0)


def deep_time_us(a, b, cpus):
    d = deltas(a, b)
    return sum(v["time_us"] for c in cpus for v in d.get(str(c), {}).values() if v["latency_us"] > 0)


def _last_two(path):
    lines = [json.loads(l) for l in open(path) if l.strip()]
    if len(lines) < 2:
        raise ValueError(f"{path}: fewer than two snapshots")
    return lines[-2], lines[-1]


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--out")
    ap.add_argument("--label", default="")
    ap.add_argument("--cpus", default="0-7")
    ap.add_argument("--max-temp-c", type=float)
    ap.add_argument("--root", default="/")
    ap.add_argument("--deep-flat")
    ap.add_argument("--deep-rises")
    a = ap.parse_args(argv)
    try:
        cpus = parse_cpus(a.cpus)
    except ValueError as e:
        print(f"error: {e}", file=sys.stderr)
        return 2
    if a.deep_flat or a.deep_rises:
        x, y = _last_two(a.deep_flat or a.deep_rises)
        inc = deep_usage_increase(x, y, cpus)
        per = {c: sum(v["usage"] for v in d.values() if v["latency_us"] > 0) for c, d in deltas(x, y).items() if int(c) in cpus}
        dt = (y["host_mono_ns"] - x["host_mono_ns"]) / 1e9
        print(f"deep_usage_increase {inc} over {dt:.3f} s between '{x['label']}' and '{y['label']}'; per cpu {per}")
        if a.deep_flat:
            return 0 if inc == 0 else 1
        return 0 if inc > 0 else 1
    if not a.out:
        print("error: --out is required", file=sys.stderr)
        return 2
    s = read_snapshot(a.root, cpus, a.label)
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "a") as f:
        f.write(json.dumps(s, sort_keys=True) + "\n")
    mt = max_temp_c(s)
    print(f"snapshot '{a.label}': cpus {a.cpus}, max temperature {mt} C, errors {len(s['errors'])}")
    if a.max_temp_c is not None and mt is not None and mt >= a.max_temp_c:
        print(f"TEMPERATURE LIMIT: {mt} C >= {a.max_temp_c} C")
        return 3
    return 0


if __name__ == "__main__":
    sys.exit(main())
