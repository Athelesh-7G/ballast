#!/usr/bin/env python3
"""scripts/make-sim-manifests.py: derive the simulator manifests sim/manifests/*.json from the templates
config/manifests/*.json (docs/SIM_SPEC.md S-29).

Each simulator manifest is its template, byte for byte, except two values shortened like SPEC §14.2's M1 to keep
traces small ([ASSUMPTION] test values): "hold_down_s": 10 -> 1 and "rollback_window_s": 60 -> 1. The package
placeholders stay. Each replacement must match exactly once, or the script stops.

Usage: scripts/make-sim-manifests.py [--check]
  default  write sim/manifests/<template name>; an existing file that differs is never overwritten (exit 1)
  --check  write nothing; exit 0 iff every simulator manifest exists and equals its derivation
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "config" / "manifests"
DST = ROOT / "sim" / "manifests"
EDITS = [('"hold_down_s": 10,', '"hold_down_s": 1,'), ('"rollback_window_s": 60,', '"rollback_window_s": 1,')]


def derive(text, name):
    for old, new in EDITS:
        if text.count(old) != 1:
            sys.exit(f"make-sim-manifests: {name}: expected exactly one {old!r}")
        text = text.replace(old, new)
    return text


def main(argv):
    check = argv[1:] == ["--check"]
    if argv[1:] and not check:
        sys.exit(__doc__)
    templates = sorted(SRC.glob("*.json"))
    if not templates:
        sys.exit("make-sim-manifests: no templates in config/manifests")
    bad = 0
    for t in templates:
        want = derive(t.read_text(encoding="ascii"), t.name)
        out = DST / t.name
        have = out.read_text(encoding="ascii") if out.exists() else None
        rel = out.relative_to(ROOT)
        if have == want:
            print(f"ok      {rel}")
        elif check:
            print(f"DIFFERS {rel}" if have is not None else f"MISSING {rel}")
            bad += 1
        elif have is not None:
            print(f"REFUSED {rel}: exists and differs (review and move it first)")
            bad += 1
        else:
            DST.mkdir(parents=True, exist_ok=True)
            out.write_text(want, encoding="ascii")
            print(f"wrote   {rel}")
    print(f"make-sim-manifests: {len(templates)} templates, {bad} problems")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
