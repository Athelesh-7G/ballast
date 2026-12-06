#!/usr/bin/env python3
"""scripts/host-power.py: host power-source and power-profile timing precondition (PROMPT 24, user decision
2026-12-06, after a series ran into battery power). Read-only: it reads sysfs and `powerprofilesctl get` and never
changes anything (the USER plugs in AC and sets the profile).

  scripts/host-power.py check [--root DIR]
      prints {"supplies": {name: {type, online, status, capacity}}, "ac_online": "1"|"0"|null,
      "power_profile": "<text>"|null, "ok": bool}; exit 0 only when a supply of type "Mains" reads online exactly "1"
      and the power profile is exactly "performance"; exit 5 otherwise (no Mains supply, unreadable, garbage, another
      profile: fail closed).
--root replaces /sys/class/power_supply (default: $BALLAST_SYSFS_POWER or /sys/class/power_supply). Test hooks:
$BALLAST_POWER_PROFILE gives the profile text instead of running the command; $BALLAST_POWER_PROFILE_CMD replaces
the command `powerprofilesctl get`."""
import argparse, json, os, subprocess, sys


def rd(p):
    try:
        return open(p).read().strip()
    except OSError:
        return None


def supplies(root):
    out = {}
    try:
        names = sorted(os.listdir(root))
    except OSError:
        return out
    for n in names:
        d = os.path.join(root, n)
        out[n] = {k: rd(os.path.join(d, k)) for k in ("type", "online", "status", "capacity")}
    return out


def profile():
    if "BALLAST_POWER_PROFILE" in os.environ:
        return os.environ["BALLAST_POWER_PROFILE"].strip() or None
    cmd = os.environ.get("BALLAST_POWER_PROFILE_CMD", "powerprofilesctl get")
    try:
        r = subprocess.run(cmd, shell=True, capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.SubprocessError):
        return None
    return r.stdout.strip() or None if r.returncode == 0 else None


def state(root):
    s = supplies(root)
    mains = [v["online"] for v in s.values() if v.get("type") == "Mains"]
    # "1" if any Mains supply is online; "0" if all read "0"; None (fail closed) if none exists or a value is garbage
    ac = "1" if "1" in mains else ("0" if mains and all(m == "0" for m in mains) else None)
    p = profile()
    return {"supplies": s, "ac_online": ac, "power_profile": p, "ok": ac == "1" and p == "performance"}


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["check"])
    ap.add_argument("--root", default=os.environ.get("BALLAST_SYSFS_POWER", "/sys/class/power_supply"))
    a = ap.parse_args(argv)
    st = state(a.root)
    print(json.dumps(st, sort_keys=True))
    return 0 if st["ok"] else 5


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
