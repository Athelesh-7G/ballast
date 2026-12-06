#!/usr/bin/env python3
"""scripts/lib/candidate-configs.py: the A9 test container configurations of the telematics-agent candidates.
These are for functional tests only; they are NOT the deployment manifests of plan §3.4 (a later step).

  candidate-configs.py --out DIR --pod-id ID [--port P]   render all six configs (render-config.py) into DIR
  candidate-configs.py --args VARIANT MASK POD_ID [--port P]   print the render-config arguments, one per line

Variants: 140, 150 (no worker; mask 0x8 = CPU 3, plan §5.2 default home of non-critical services), 150rc2 and
150rc3 (worker on, FIFO 60; masks 0x2 = CPU 1, the misconfigured steering placement, and 0x8 = CPU 3, the comfort
placement). cpu_affinity is a hex mask STRING (A7, plan §5.2). Always run_as_user 10:10 (non-root candidates).
Networking per the A7 recipe (P-A7-1): config.command + config.args, PATH/LD_LIBRARY_PATH envs, /dev/socket mount.
Worker settings are passed explicitly: rc2 busy 6000 us (plan §316, user decision), rc3 2500 us (A13 ladder choice, PROMPT 22 W4); period_us
10050 for both (P-A13-1, PROMPT 22: the plan's "per 10 ms" is the NOMINAL period; a WORKLOAD-MODEL decision so that the
worker/lka_steer phase changes within a trial [ASSUMPTION]); render_args(period_us=...) overrides it (1000..1000000, > busy_us).
A11: 150rc4, 150rc5, 200 (0x8 only; rendered with --args); --data-variant X|Y|Z adds the P-A9-1 retest mount (Z: A13, /dev/shmem)."""
import argparse, json, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
VARIANTS = {"140": {"tag": "1.4.0", "worker": None, "masks": ["0x8"]},
            "150": {"tag": "1.5.0", "worker": None, "masks": ["0x8"]},
            "150rc2": {"tag": "1.5.0-rc2", "worker": {"prio": 60, "period_us": 10050, "busy_us": 6000}, "masks": ["0x2", "0x8"]},
            "150rc3": {"tag": "1.5.0-rc3", "worker": {"prio": 60, "period_us": 10050, "busy_us": 2500}, "masks": ["0x2", "0x8"]},
            # A11 (Prompt 17): declared faults rc4 (abort at start) and rc5 (never ready), and 2.0.0 (v1 -> v2 migration)
            "150rc4": {"tag": "1.5.0-rc4", "worker": None, "masks": ["0x8"]},
            "150rc5": {"tag": "1.5.0-rc5", "worker": None, "masks": ["0x8"]},
            "200": {"tag": "2.0.0", "worker": None, "masks": ["0x8"]}}
A9_VARIANTS = ("140", "150", "150rc2", "150rc3")
A11_VARIANTS = ("150rc4", "150rc5", "200")
PORT = 18080
# A10 Task 7 (P-A9-1): per-service host data directory, created and chowned 10:10 by root at provisioning, mounted at
# the agent's data path. A config mount is a process-manager symbolic link to the host path with no read-only option
# (plan §17 caveat; P-A7-1): isolation rests on file ownership and the network jail.
DATA_MOUNT = ("/data/telematics", "/data/ballast-cand/telematics")
DATA_VARIANTS = ("140", "150")
# A11 Task 4 (P-A9-1 retest, user decision): X = the agent's default path on both sides (/data/telematics); Y = a
# path under /data/ballast-cand on both sides with TA_DATA_BASE set through config.envs. Root prepares the host
# directory (mkdir -p, chown 10:10) before the first container.
A11_DATA = {"X": {"mount": ("/data/telematics", "/data/telematics"), "env": None},
            "Y": {"mount": ("/data/ballast-cand/telematics", "/data/ballast-cand/telematics"), "env": "TA_DATA_BASE=/data/ballast-cand"},
            # A13 Task 5 (PROMPT 20 D-3, variant Z): RAM-backed /dev/shmem/telematics, same path inside and outside (host
            # directory created and chowned 10:10 by root); scenario 13 needs rollback integrity, not reboot durability
            "Z": {"mount": ("/dev/shmem/telematics", "/dev/shmem/telematics"), "env": "TA_DATA_BASE=/dev/shmem"}}
A11_DATA_VARIANTS = ("140", "150", "200")
# The agent's own bounds for --worker-period-us (workloads/telematics-agent/ta_logic.c), plus busy_us < period_us.
PERIOD_MIN_US, PERIOD_MAX_US = 1000, 1000000
# PROMPT 24 E2 (P0-rc2-cpu2): DIAGNOSTIC placements, never a normal deployment: accepted only with diag=True
# (--diag); not in combos(). 0x4 = CPU 2, the planned supervisor CPU.
DIAG_MASKS = {"150rc2": ["0x4"]}


def parse_period_us(v):
    """A worker period in us: an int or a string of decimal digits, PERIOD_MIN_US..PERIOD_MAX_US; ValueError otherwise."""
    if isinstance(v, bool) or not (isinstance(v, int) or (isinstance(v, str) and v.isascii() and v.isdigit())):
        raise ValueError(f"period_us must be an integer number of us, got {v!r}")
    n = int(v)
    if not PERIOD_MIN_US <= n <= PERIOD_MAX_US:
        raise ValueError(f"period_us {n} outside {PERIOD_MIN_US}..{PERIOD_MAX_US}")
    return n


def combos():
    """The six A9 test configurations (A11 variants are rendered one at a time with --args)."""
    return [(v, m) for v in A9_VARIANTS for m in VARIANTS[v]["masks"]]


def image_ref(v):
    return f"local/telematics-agent-{v}:{VARIANTS[v]['tag']}"


def container_name(v, mask, data_mount=False, data_variant=None):
    if data_variant:
        return f"ballast-a11-ta{v}-m{mask[2:]}-d{data_variant}"
    if v in A11_VARIANTS:
        return f"ballast-a11-ta{v}-m{mask[2:]}"
    return f"ballast-a10-ta{v}-m{mask[2:]}-data" if data_mount else f"ballast-a9-ta{v}-m{mask[2:]}"


def data_combos():
    return [(v, m) for v in DATA_VARIANTS for m in VARIANTS[v]["masks"]]


def render_args(v, mask, pod_id, port=PORT, data_mount=False, data_variant=None, period_us=None, diag=False):
    if data_mount and data_variant:
        raise ValueError("data_mount (A10) and data_variant (A11) are exclusive")
    if data_variant is not None and data_variant not in A11_DATA:
        raise ValueError(f"unknown data variant {data_variant} ({sorted(A11_DATA)})")
    if data_variant and v not in A11_DATA_VARIANTS:
        raise ValueError(f"the A11 data-variant configs are for {A11_DATA_VARIANTS} only")
    if data_mount and v not in DATA_VARIANTS:
        raise ValueError(f"the data-directory test configs are for {DATA_VARIANTS} only")
    if v not in VARIANTS:
        raise ValueError(f"unknown variant {v}")
    if mask not in VARIANTS[v]["masks"] + (DIAG_MASKS.get(v, []) if diag else []):
        raise ValueError(f"mask {mask} is not a test placement of {v} ({VARIANTS[v]['masks']})")
    a = ["--pod-id", pod_id, "--name", container_name(v, mask, data_mount, data_variant), "--image", image_ref(v), "--run-as", "10:10",
         "--command=/telematics_agent", "--arg=--port", f"--arg={port}"]
    w = VARIANTS[v]["worker"]
    if period_us is not None and not w:
        raise ValueError(f"{v} has no worker: period_us does not apply")
    if w:
        w = dict(w, period_us=parse_period_us(w["period_us"] if period_us is None else period_us))
        if not w["busy_us"] < w["period_us"]:
            raise ValueError(f"busy_us {w['busy_us']} must be below period_us {w['period_us']}")
        a += ["--arg=--worker", "--arg=on", "--arg=--worker-prio", f"--arg={w['prio']}", "--arg=--worker-period-us", f"--arg={w['period_us']}",
              "--arg=--worker-busy-us", f"--arg={w['busy_us']}"]
    a += ["--arg=--selftest-prio-70", "--env", "PATH=/proc/boot:/system/lib", "--env", "LD_LIBRARY_PATH=/proc/boot:/system/lib",
          "--mount", "/dev/socket=/dev/socket"] + (["--mount", f"{DATA_MOUNT[0]}={DATA_MOUNT[1]}"] if data_mount else [])
    if data_variant:
        dv = A11_DATA[data_variant]
        a += ["--mount", f"{dv['mount'][0]}={dv['mount'][1]}"] + (["--env", dv["env"]] if dv["env"] else [])
    a += ["--cpu-affinity", mask]
    return a


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out"); ap.add_argument("--pod-id"); ap.add_argument("--port", type=int, default=PORT)
    ap.add_argument("--args", nargs=3, metavar=("VARIANT", "MASK", "POD_ID"))
    ap.add_argument("--data-mount", action="store_true", help="A10 P-A9-1 test configs (1.4.0/1.5.0 with the data directory mount)")
    ap.add_argument("--data-variant", choices=sorted(A11_DATA), help="A11 P-A9-1 retest mount variant (with --args only)")
    ap.add_argument("--diag", action="store_true", help="allow a DIAGNOSTIC placement (DIAG_MASKS; PROMPT 24 P0 only; with --args)")
    a = ap.parse_args()
    if a.args:
        print("\n".join(render_args(a.args[0], a.args[1], a.args[2], a.port, a.data_mount, a.data_variant, diag=a.diag)))
        return 0
    if not (a.out and a.pod_id):
        ap.error("--out and --pod-id are required")
    os.makedirs(a.out, exist_ok=True)
    for v, m in (data_combos() if a.data_mount else combos()):
        r = subprocess.run([sys.executable, os.path.join(HERE, "render-config.py"), "container"] + render_args(v, m, a.pod_id, a.port, a.data_mount), capture_output=True, text=True)
        if r.returncode:
            sys.exit(f"render-config failed for {v} {m}: {r.stderr}")
        json.loads(r.stdout)
        with open(os.path.join(a.out, f"{container_name(v, m, a.data_mount)}.json"), "w") as f:
            f.write(r.stdout)
    print(f"wrote {len(data_combos() if a.data_mount else combos())} configs to {a.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
