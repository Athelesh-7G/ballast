#!/usr/bin/env python3
"""scripts/lib/candidate-configs.py: the A9 test container configurations of the telematics-agent candidates.
These are for functional tests only; they are NOT the deployment manifests of plan §3.4 (a later step).

  candidate-configs.py --out DIR --pod-id ID [--port P]   render all six configs (render-config.py) into DIR
  candidate-configs.py --args VARIANT MASK POD_ID [--port P]   print the render-config arguments, one per line

Variants: 140, 150 (no worker; mask 0x8 = CPU 3, plan §5.2 default home of non-critical services), 150rc2 and
150rc3 (worker on, FIFO 60; masks 0x2 = CPU 1, the misconfigured steering placement, and 0x8 = CPU 3, the comfort
placement). cpu_affinity is a hex mask STRING (A7, plan §5.2). Always run_as_user 10:10 (non-root candidates).
Networking per the A7 recipe (P-A7-1): config.command + config.args, PATH/LD_LIBRARY_PATH envs, /dev/socket mount.
Worker settings are passed explicitly: rc2 busy 6000 us (plan §316, user decision), rc3 3500 us [ASSUMPTION]."""
import argparse, json, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
VARIANTS = {"140": {"tag": "1.4.0", "worker": None, "masks": ["0x8"]},
            "150": {"tag": "1.5.0", "worker": None, "masks": ["0x8"]},
            "150rc2": {"tag": "1.5.0-rc2", "worker": {"prio": 60, "period_us": 10000, "busy_us": 6000}, "masks": ["0x2", "0x8"]},
            "150rc3": {"tag": "1.5.0-rc3", "worker": {"prio": 60, "period_us": 10000, "busy_us": 3500}, "masks": ["0x2", "0x8"]}}
PORT = 18080
# A10 Task 7 (P-A9-1): per-service host data directory, created and chowned 10:10 by root at provisioning, mounted at
# the agent's data path. A config mount is a process-manager symbolic link to the host path with no read-only option
# (plan §17 caveat; P-A7-1): isolation rests on file ownership and the network jail.
DATA_MOUNT = ("/data/telematics", "/data/ballast-cand/telematics")
DATA_VARIANTS = ("140", "150")


def combos():
    return [(v, m) for v, d in VARIANTS.items() for m in d["masks"]]


def image_ref(v):
    return f"local/telematics-agent-{v}:{VARIANTS[v]['tag']}"


def container_name(v, mask, data_mount=False):
    return f"ballast-a10-ta{v}-m{mask[2:]}-data" if data_mount else f"ballast-a9-ta{v}-m{mask[2:]}"


def data_combos():
    return [(v, m) for v in DATA_VARIANTS for m in VARIANTS[v]["masks"]]


def render_args(v, mask, pod_id, port=PORT, data_mount=False):
    if data_mount and v not in DATA_VARIANTS:
        raise ValueError(f"the data-directory test configs are for {DATA_VARIANTS} only")
    if v not in VARIANTS:
        raise ValueError(f"unknown variant {v}")
    if mask not in VARIANTS[v]["masks"]:
        raise ValueError(f"mask {mask} is not a test placement of {v} ({VARIANTS[v]['masks']})")
    a = ["--pod-id", pod_id, "--name", container_name(v, mask, data_mount), "--image", image_ref(v), "--run-as", "10:10",
         "--command=/telematics_agent", "--arg=--port", f"--arg={port}"]
    w = VARIANTS[v]["worker"]
    if w:
        a += ["--arg=--worker", "--arg=on", "--arg=--worker-prio", f"--arg={w['prio']}", "--arg=--worker-period-us", f"--arg={w['period_us']}",
              "--arg=--worker-busy-us", f"--arg={w['busy_us']}"]
    a += ["--arg=--selftest-prio-70", "--env", "PATH=/proc/boot:/system/lib", "--env", "LD_LIBRARY_PATH=/proc/boot:/system/lib",
          "--mount", "/dev/socket=/dev/socket"] + (["--mount", f"{DATA_MOUNT[0]}={DATA_MOUNT[1]}"] if data_mount else []) + ["--cpu-affinity", mask]
    return a


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out"); ap.add_argument("--pod-id"); ap.add_argument("--port", type=int, default=PORT)
    ap.add_argument("--args", nargs=3, metavar=("VARIANT", "MASK", "POD_ID"))
    ap.add_argument("--data-mount", action="store_true", help="A10 P-A9-1 test configs (1.4.0/1.5.0 with the data directory mount)")
    a = ap.parse_args()
    if a.args:
        print("\n".join(render_args(a.args[0], a.args[1], a.args[2], a.port, a.data_mount)))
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
