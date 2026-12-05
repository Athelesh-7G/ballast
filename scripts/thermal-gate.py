#!/usr/bin/env python3
"""scripts/thermal-gate.py: host pre-trial thermal gate and package-temperature sampler (A12, PROMPT 20 user decision
after the first throttled trial). Read-only: it reads the x86_pkg_temp thermal zone and changes no host setting.

  scripts/thermal-gate.py gate --t-gate-c C --poll-s P --bound-s B [--out FILE] [--root DIR]
      waits until the package temperature is <= C, reading it every P s, for at most B s. Prints one JSON line
      {"result": "pass"|"bound_exceeded", "t_gate_c", "poll_s", "bound_s", "waited_s", "temp_first_c",
       "temp_pass_c", "lowest_c", "samples"}; appends it to FILE if given. Exit 0 pass, 4 bound exceeded,
      2 usage or no x86_pkg_temp zone.
  scripts/thermal-gate.py sample --interval-s I --duration-s D --out FILE [--root DIR]
      appends "<host monotonic s> <package temp C>" every I s for D s (the in-trial peak; one sysfs read per sample).
  scripts/thermal-gate.py peak FILE      prints "peak_c=<max> samples=<n>" from a sample file.
The gate value is a parameter of the caller (config/a13.json thermal_gate, with its evidence); this tool never
changes it. --root replaces /sys/class/thermal for tests."""
import argparse, json, os, sys, time


def pkg_zone(root):
    for z in sorted(os.listdir(root)):
        p = os.path.join(root, z)
        try:
            if open(os.path.join(p, "type")).read().strip() == "x86_pkg_temp":
                return os.path.join(p, "temp")
        except OSError:
            continue
    return None


def read_c(path):
    return int(open(path).read().strip()) / 1000.0


def gate(read, sleep, now, t_gate_c, poll_s, bound_s):
    """Pure gate logic with injected effects. Returns the result dict."""
    t0 = now()
    first = cur = read()
    lowest = cur
    n = 1
    while cur > t_gate_c:
        if now() - t0 + poll_s > bound_s:
            return {"result": "bound_exceeded", "t_gate_c": t_gate_c, "poll_s": poll_s, "bound_s": bound_s, "waited_s": round(now() - t0, 3),
                    "temp_first_c": first, "temp_pass_c": None, "lowest_c": lowest, "samples": n}
        sleep(poll_s)
        cur = read(); n += 1
        lowest = min(lowest, cur)
    return {"result": "pass", "t_gate_c": t_gate_c, "poll_s": poll_s, "bound_s": bound_s, "waited_s": round(now() - t0, 3),
            "temp_first_c": first, "temp_pass_c": cur, "lowest_c": lowest, "samples": n}


def main(argv):
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    g = sub.add_parser("gate"); g.add_argument("--t-gate-c", type=float, required=True); g.add_argument("--poll-s", type=float, required=True)
    g.add_argument("--bound-s", type=float, required=True); g.add_argument("--out"); g.add_argument("--root", default="/sys/class/thermal")
    s = sub.add_parser("sample"); s.add_argument("--interval-s", type=float, required=True); s.add_argument("--duration-s", type=float, required=True)
    s.add_argument("--out", required=True); s.add_argument("--root", default="/sys/class/thermal")
    k = sub.add_parser("peak"); k.add_argument("file")
    a = ap.parse_args(argv)
    if a.cmd == "peak":
        v = [float(l.split()[1]) for l in open(a.file) if len(l.split()) == 2]
        print(f"peak_c={max(v) if v else 'none'} samples={len(v)}")
        return 0
    z = pkg_zone(a.root)
    if z is None:
        print("thermal-gate: no x86_pkg_temp zone", file=sys.stderr)
        return 2
    if a.cmd == "gate":
        if a.t_gate_c <= 0 or a.poll_s <= 0 or a.bound_s <= 0:
            ap.error("values must be positive")
        r = gate(lambda: read_c(z), time.sleep, time.monotonic, a.t_gate_c, a.poll_s, a.bound_s)
        line = json.dumps(r)
        print(line)
        if a.out:
            with open(a.out, "a") as f:
                f.write(line + "\n")
        return 0 if r["result"] == "pass" else 4
    end = time.monotonic() + a.duration_s
    with open(a.out, "a") as f:
        while time.monotonic() < end:
            f.write(f"{time.monotonic():.3f} {read_c(z):.1f}\n"); f.flush()
            time.sleep(a.interval_s)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
