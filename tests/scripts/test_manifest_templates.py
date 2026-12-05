#!/usr/bin/env python3
"""B2 Task 4: every template in config/manifests/ parses with the C parser (build/host/parse/mfcheck dump) to exactly
the values that this script extracts from the same file with Python's json module (an independent reading).

Usage: tests/scripts/test_manifest_templates.py [MFCHECK]   (default build/host/parse/mfcheck; build it first)
Stops at the first failed template (exit 1)."""
import json, os, subprocess, sys

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "scripts", "lib"))
import manifest_check  # noqa: E402  (allowed CPU set from config/functions.json, the same source as the checker)

MODE_BITS = {"PARKED": 2, "DRIVE": 4}
STAGE_BITS = {"START": 1, "PROMOTE": 2}


def expected(d):
    v, p, t, r, pl, rd, po = (d["version"], d["package"], d["target"], d["requires"], d["placement"], d["readiness"],
                              d["policy"])
    sc = pl["security_context"]
    return [
        ("update_id", d["update_id"]), ("service", d["service"]),
        ("version.from", v["from"]), ("version.to", v["to"]),
        ("package.file", p["file"]), ("package.sha256", p["sha256"]), ("package.image_ref", p["image_ref"]),
        ("target.ecu_id", t["ecu_id"]), ("target.arch", t["arch"]), ("target.qnx", t["qnx"]),
        ("target.baseline", t["baseline"]),
        ("requires.running_version", r["running_version"]),
        ("requires.vehicle_mode_mask", sum(MODE_BITS[m] for m in r["vehicle_mode"])),
        ("placement.cpu_affinity", pl["cpu_affinity"][0]), ("placement.priority_cap", pl["priority_cap"]),
        ("placement.security_context.run_as_user", sc["run_as_user"]),
        ("placement.security_context.run_as_group", sc["run_as_group"]),
        ("readiness.port", rd["port"]), ("readiness.path", rd["path"]),
        ("readiness.probe_timeout_ms", rd["probe_timeout_ms"]),
        ("readiness.readiness_timeout_s", rd["readiness_timeout_s"]),
        ("policy.window_ms", po["window_ms"]), ("policy.precondition_timeout_s", po["precondition_timeout_s"]),
        ("policy.precondition_recheck_mask", sum(STAGE_BITS[s] for s in po["precondition_recheck"])),
        ("policy.hold_down_s", po["hold_down_s"]), ("policy.rollback_window_s", po["rollback_window_s"]),
        ("policy.evidence_timeout_s", po["evidence_timeout_s"]),
        ("policy.watch_evidence_timeout_s", po["watch_evidence_timeout_s"]),
    ]


def main(argv):
    tool = argv[1] if len(argv) > 1 else os.path.join(REPO, "build", "host", "parse", "mfcheck")
    mask = sum(1 << c for c in manifest_check.allowed_cpus())
    tdir = os.path.join(REPO, "config", "manifests")
    names = sorted(f for f in os.listdir(tdir) if f.endswith(".json"))
    if len(names) != 9:
        print(f"FAIL expected 9 templates, found {len(names)}")
        return 1
    for name in names:
        path = os.path.join(tdir, name)
        with open(path, "rb") as fh:
            d = json.loads(fh.read().decode("utf-8"))
        want = "".join(f"{k}={v}\n" for k, v in expected(d))
        r = subprocess.run([tool, "dump", "--cpus", hex(mask), path], capture_output=True, text=True)
        if r.returncode != 0 or r.stdout != want:
            print(f"FAIL {name}: rc={r.returncode}")
            for a, b in zip(want.splitlines(), r.stdout.splitlines() + [""] * 40):
                if a != b:
                    print(f"    want {a!r}\n    got  {b!r}")
            print(r.stdout[:400] + r.stderr[:400])
            return 1
        print(f"ok   {name}: {len(expected(d))} fields equal")
    print(f"tests/scripts/test_manifest_templates.py: {len(names)} templates, 0 failed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
