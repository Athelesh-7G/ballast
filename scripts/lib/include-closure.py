#!/usr/bin/env python3
"""scripts/lib/include-closure.py [--root DIR] SRC: print, one per line and sorted, the root-relative paths of the C
source SRC and of every file reachable through quoted local includes (#include "path", resolved relative to the
including file). System includes (<...>) are ignored; cycles terminate. Exit 1 if SRC or a local include is missing
or resolves outside the root. Used by scripts/build-container-image.sh (source_commit, uncommitted-source check,
lock field source_deps) and scripts/build-candidates.sh (stale check), A11."""
import argparse, os, re, sys

INC = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.M)


def closure(root, src):
    root = os.path.realpath(root)
    seen, todo = set(), [os.path.normpath(os.path.join(root, src))]
    while todo:
        p = todo.pop()
        rel = os.path.relpath(p, root)
        if rel.startswith(".."):
            raise ValueError(f"include resolves outside the root: {rel}")
        if rel in seen:
            continue
        if not os.path.isfile(p):
            raise ValueError(f"missing: {rel}")
        seen.add(rel)
        for inc in INC.findall(open(p, errors="replace").read()):
            todo.append(os.path.normpath(os.path.join(os.path.dirname(p), inc)))
    return sorted(seen)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    ap.add_argument("src")
    a = ap.parse_args()
    try:
        print("\n".join(closure(a.root, a.src)))
    except ValueError as e:
        print(f"include-closure: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
