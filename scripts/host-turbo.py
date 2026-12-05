#!/usr/bin/env python3
"""scripts/host-turbo.py: host turbo-off timing precondition (PROMPT 21, P-A12-2) and diagnostic frequency samples.
Read-only: it reads sysfs and never writes it (the USER sets no_turbo with sudo; it does not persist across reboots).

  scripts/host-turbo.py check [--root DIR]
      prints {"no_turbo": "<text>"|null, "scaling_driver": ..., "ok": bool}; exit 0 only when
      <root>/intel_pstate/no_turbo reads exactly "1"; exit 5 otherwise (0, missing, unreadable, garbage: fail closed).
  scripts/host-turbo.py sample --cpus LIST --n N --interval-s S --label L --out FILE [--root DIR]
      appends one JSON line {"label", "wall", "no_turbo", "scaling_driver", "freq_khz": {cpu: [N samples]}} from
      <root>/cpu<c>/cpufreq/scaling_cur_freq (null for an unreadable CPU). DIAGNOSTIC evidence only: intel_pstate still
      changes the frequency dynamically with turbo off; a frequency never decides trial validity (the unchanged
      thermal_throttle counter rule does).
--root replaces /sys/devices/system/cpu (default: $BALLAST_SYSFS_CPU or /sys/devices/system/cpu), the test hook."""
import argparse, datetime, json, os, sys, time


def rd(p):
    try:
        return open(p).read().strip()
    except OSError:
        return None


def state(root):
    nt = rd(os.path.join(root, "intel_pstate", "no_turbo"))
    drv = rd(os.path.join(root, "cpu0", "cpufreq", "scaling_driver"))
    return nt, drv


def cpus(spec):
    out = []
    for part in spec.split(","):
        a, _, b = part.partition("-")
        out += list(range(int(a), int(b) + 1)) if b else [int(a)]
    return out


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=os.environ.get("BALLAST_SYSFS_CPU", "/sys/devices/system/cpu"))
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("check"); c.add_argument("--root", dest="root2")
    s = sub.add_parser("sample"); s.add_argument("--root", dest="root2"); s.add_argument("--cpus", required=True)
    s.add_argument("--n", type=int, required=True); s.add_argument("--interval-s", type=float, required=True)
    s.add_argument("--label", required=True); s.add_argument("--out", required=True)
    a = ap.parse_args(argv)
    root = a.root2 or a.root
    nt, drv = state(root)
    if a.cmd == "check":
        ok = nt == "1"
        print(json.dumps({"no_turbo": nt, "scaling_driver": drv, "ok": ok}))
        if not ok:
            print(f"host-turbo: intel_pstate/no_turbo is {nt!r}, not '1' (the user runs: echo 1 | sudo tee "
                  "/sys/devices/system/cpu/intel_pstate/no_turbo)", file=sys.stderr)
        return 0 if ok else 5
    if a.n < 1 or a.interval_s < 0:
        ap.error("--n must be >= 1 and --interval-s >= 0")
    cl = cpus(a.cpus)
    f = {str(x): [] for x in cl}
    for i in range(a.n):
        for x in cl:
            v = rd(os.path.join(root, f"cpu{x}", "cpufreq", "scaling_cur_freq"))
            f[str(x)].append(int(v) if v and v.isdigit() else None)
        if i + 1 < a.n:
            time.sleep(a.interval_s)
    line = {"label": a.label, "wall": datetime.datetime.now().astimezone().isoformat(timespec="seconds"),
            "no_turbo": nt, "scaling_driver": drv, "freq_khz": f}
    with open(a.out, "a") as fh:
        fh.write(json.dumps(line) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
