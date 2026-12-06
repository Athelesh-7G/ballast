#!/usr/bin/env python3
"""scripts/lib/pidin_residents.py: parse `pidin -F '%a %b %N %p %J %i'` (QNX; one thread line "pid tid name prioP STATE"
followed by "Runmask : 0x..." and "Inherit Mask: 0x..." lines) and select the threads whose runmask includes a CPU
(PROMPT 24 E2: the CPU 2 residents snapshot of a P0 trial). pinned = runmask is exactly that CPU; shared = the CPU
is in the runmask together with others. A thread without a Runmask line keeps runmask None and is not selected.
  pidin_residents.py [--brief] FILE CPU     prints the selection as JSON (--brief: one line)"""
import json, re, sys

_T = re.compile(r"^\s*(\d+)\s+(\d+)\s+(.*?)\s+(\d+)([a-z])\s+(\S+)\s*$")


def parse(text):
    out = []
    for line in text.splitlines():
        m = _T.match(line)
        if m:
            out.append({"pid": int(m[1]), "tid": int(m[2]), "name": m[3], "prio": int(m[4]), "policy": m[5], "state": m[6],
                        "runmask": None, "inherit": None})
        elif out and "Runmask" in line and ":" in line:
            out[-1]["runmask"] = line.split(":", 1)[1].strip()
        elif out and "Inherit Mask" in line and ":" in line:
            out[-1]["inherit"] = line.split(":", 1)[1].strip()
    return out


def residents(threads, cpu):
    bit = 1 << cpu
    pinned, shared = [], []
    for t in threads:
        if t["runmask"] is None:
            continue
        m = int(t["runmask"], 16)
        if m == bit:
            pinned.append(t)
        elif m & bit:
            shared.append(t)
    return {"cpu": cpu, "pinned": pinned, "shared": shared, "shared_count": len(shared)}


def brief(r):
    return (f"{len(r['pinned'])} pinned to CPU {r['cpu']}: " + ", ".join(f"{x['name']}/{x['tid']} {x['prio']}{x['policy']}" for x in r["pinned"])
            + f"; {r['shared_count']} shared")


if __name__ == "__main__":
    a = [x for x in sys.argv[1:] if x != "--brief"]
    r = residents(parse(open(a[0]).read()), int(a[1]))
    print(brief(r) if "--brief" in sys.argv[1:] else json.dumps(r, indent=1))
