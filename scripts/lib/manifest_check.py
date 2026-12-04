#!/usr/bin/env python3
"""A10 Task 8: pure checks and filling of update manifests (plan §3.4 field names, §511 placement rule).

  mask(cpus)            placement.cpu_affinity (a LIST of CPU numbers) -> hex mask string ("0x8"); ValueError on an
                        empty list, a non-list, an unknown CPU (guest has CPUs 0..3) or a repeated CPU.
  allowed_cpus(path)    the system-level allowed candidate CPU set, read from config/functions.json: every function
                        profile's allowed_candidate_cpus must exist and be equal (A11 decision: {1, 3}); ValueError else.
  forbidden(cpus, allowed)  True if any CPU of the list is outside the allowed set.
  check_template(d, allowed=None)  list of rule violations (empty = conforms): exact §3.4 key sets, single-CPU
                        placement (§511: a multi-CPU list such as [1,3] -> 0xa is not a known cluster mask and is
                        refused), every CPU in the allowed set (default: allowed_cpus() of config/functions.json),
                        priority_cap 1..60, run_as 10:10, package placeholders or a filled file/sha256.
  fill(d, file, sha)    copy of d with package.file and package.sha256 set (sha must be 64 lowercase hex).
CLI: manifest_check.py fill TEMPLATE ARCHIVE OUT   (sha256 computed from ARCHIVE; OUT must not exist)
     manifest_check.py check FILE...               (exit 1 on any violation)
No clock, no network; the CLI only reads the given files and writes OUT."""
import copy, hashlib, json, os, re, sys

PH_FILE = "@PACKAGE_FILE@"
PH_SHA = "@PACKAGE_SHA256@"
GUEST_CPUS = 4  # [PLATFORM] the QEMU guest has 4 vCPUs (gate; mkqnximage --cpu=4)
FUNCTIONS_JSON = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "config", "functions.json")
KEYS = {"": {"update_id", "service", "version", "package", "target", "requires", "placement", "readiness", "policy"},
        "version": {"from", "to"}, "package": {"file", "sha256", "image_ref"},
        "target": {"ecu_id", "arch", "qnx", "baseline"}, "requires": {"running_version", "vehicle_mode"},
        "placement": {"cpu_affinity", "priority_cap", "security_context"},
        "security_context": {"run_as_user", "run_as_group"},
        "readiness": {"port", "path", "probe_timeout_ms", "readiness_timeout_s"},
        "policy": {"window_ms", "precondition_timeout_s", "precondition_recheck", "hold_down_s", "rollback_window_s",
                   "evidence_timeout_s", "watch_evidence_timeout_s"}}
MODES = {"PARKED", "DRIVE"}
HEX64 = re.compile(r"^[0-9a-f]{64}$")


def mask(cpus):
    if not isinstance(cpus, list) or not cpus:
        raise ValueError("cpu_affinity must be a non-empty list of CPU numbers")
    if any(type(c) is not int or c < 0 or c >= GUEST_CPUS for c in cpus):
        raise ValueError(f"unknown CPU in {cpus!r}")
    if len(set(cpus)) != len(cpus):
        raise ValueError(f"repeated CPU in {cpus!r}")
    return hex(sum(1 << c for c in cpus))


def allowed_cpus(path=FUNCTIONS_JSON):
    fns = json.load(open(path)).get("functions")
    if not isinstance(fns, dict) or not fns:
        raise ValueError(f"{path}: no function profiles")
    sets = {}
    for name, prof in fns.items():
        v = prof.get("allowed_candidate_cpus") if isinstance(prof, dict) else None
        if not isinstance(v, list) or not v or any(type(c) is not int or c < 0 for c in v):
            raise ValueError(f"{path}: functions.{name}.allowed_candidate_cpus missing or not a list of CPU numbers")
        sets[name] = frozenset(v)
    if len(set(sets.values())) != 1:
        raise ValueError(f"{path}: allowed_candidate_cpus differ between profiles: { {k: sorted(v) for k, v in sets.items()} }")
    return next(iter(sets.values()))


def forbidden(cpus, allowed):
    return any(c not in allowed for c in cpus)


def _keys(d, name, errs):
    if not isinstance(d, dict):
        errs.append(f"{name or 'manifest'}: not an object")
        return False
    want = KEYS[name]
    for k in sorted(set(d) - want):
        errs.append(f"{name or 'manifest'}: unknown field {k}")
    for k in sorted(want - set(d)):
        errs.append(f"{name or 'manifest'}: missing field {k}")
    return True


def check_template(d, allowed=None):
    if allowed is None:
        allowed = allowed_cpus()
    errs = []
    if not _keys(d, "", errs):
        return errs
    for b in ("version", "package", "target", "requires", "placement", "readiness", "policy"):
        if b in d:
            _keys(d[b], b, errs)
    pl = d.get("placement", {})
    if isinstance(pl, dict):
        if "security_context" in pl and _keys(pl["security_context"], "security_context", errs):
            sc = pl["security_context"]
            if sc.get("run_as_user") != 10 or sc.get("run_as_group") != 10:
                errs.append("security_context: run_as_user and run_as_group must be 10")
        cpus = pl.get("cpu_affinity")
        if not isinstance(cpus, list):
            errs.append("cpu_affinity must be a list of CPU numbers, never a mask")
        else:
            try:
                mask(cpus)
                if len(cpus) != 1:
                    errs.append(f"cpu_affinity {cpus}: a single CPU is required (plan §511: a multi-CPU mask is not a known cluster mask)")
                if forbidden(cpus, allowed):
                    errs.append(f"cpu_affinity {cpus}: not in the allowed candidate CPUs {sorted(allowed)} (config/functions.json)")
            except ValueError as e:
                errs.append(str(e))
        pc = pl.get("priority_cap")
        if type(pc) is not int or not 1 <= pc <= 60:
            errs.append(f"priority_cap {pc!r}: must be an integer 1..60")
    rq = d.get("requires", {})
    if isinstance(rq, dict) and "vehicle_mode" in rq:
        vm = rq["vehicle_mode"]
        if not isinstance(vm, list) or not vm or any(m not in MODES for m in vm) or len(set(vm)) != len(vm):
            errs.append(f"vehicle_mode {vm!r}: a non-empty list of PARKED/DRIVE")
    pk = d.get("package", {})
    if isinstance(pk, dict) and "file" in pk and "sha256" in pk:
        placeholder = pk["file"] == PH_FILE and pk["sha256"] == PH_SHA
        filled = isinstance(pk["file"], str) and pk["file"].endswith(".tar") and "/" not in pk["file"] and isinstance(pk["sha256"], str) and bool(HEX64.match(pk["sha256"]))
        if not (placeholder or filled):
            errs.append("package: file/sha256 must be both placeholders or a .tar name and 64 lowercase hex")
    return errs


def fill(d, file, sha):
    if not isinstance(sha, str) or not HEX64.match(sha):
        raise ValueError("sha256 must be 64 lowercase hex characters")
    if not file.endswith(".tar") or "/" in file:
        raise ValueError("package.file must be a bare .tar file name")
    f = copy.deepcopy(d)
    f["package"]["file"] = file
    f["package"]["sha256"] = sha
    return f


def _sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for b in iter(lambda: fh.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def main(argv):
    if len(argv) == 4 and argv[0] == "fill":
        tpl, arc, out = argv[1:]
        d = json.load(open(tpl))
        e = check_template(d)
        if e:
            print(f"error: {tpl}: {e}", file=sys.stderr); return 1
        if os.path.exists(out):
            print(f"error: {out} exists (never overwritten)", file=sys.stderr); return 1
        f = fill(d, os.path.basename(arc), _sha(arc))
        e = check_template(f)
        if e:
            print(f"error: filled {out}: {e}", file=sys.stderr); return 1
        with open(out, "x") as fh:
            json.dump(f, fh, indent=2); fh.write("\n")
        print(f"{out} {f['package']['file']} {f['package']['sha256']} mask {mask(f['placement']['cpu_affinity'])}")
        return 0
    if len(argv) >= 2 and argv[0] == "check":
        rc = 0
        for p in argv[1:]:
            e = check_template(json.load(open(p)))
            print(f"{p}: {'OK' if not e else e}")
            rc |= bool(e)
        return rc
    print("usage: manifest_check.py fill TEMPLATE ARCHIVE OUT | check FILE...", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
