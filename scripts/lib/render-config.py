#!/usr/bin/env python3
"""render-config.py: render a pod or container JSON config from workloads/templates/*.json.tmpl (A7).

  render-config.py pod --name N --hostname H [--network-namespace 0|2|4]
  render-config.py container --pod-id ID --name N --image REF --run-as UID[:GID]
                   [--arg A]... [--env KEY=VALUE]... [--mount CONTAINER_PATH=HOST_PATH]...
                   [--cpu-affinity STRING]

Parameters map to the QNX Containers 1.0 fields (container config appendix):
  --command        -> config.command (array of strings; overrides the image Entrypoint). A7: qcmgr
                      builds the OCI process.args from config.args ALONE (the image Entrypoint is
                      dropped), so any --arg needs --command with the executable path
  --arg            -> config.args (array of strings; overrides the image Cmd)
  --env            -> config.envs ([{"key": K, "value": V}])
  --mount          -> config.mounts ([{"container_path": C, "host_path": H}])
  --cpu-affinity   -> config.qnx.resources.cpu_affinity (string, passed through unchanged)
  --run-as         -> config.qnx.security_context.run_as_user / run_as_group
  --network-namespace -> pod config.qnx.network_namespace (0 POD default, 2 HOST, 4 NONE)
An absent option leaves its member out entirely, so with no optional options the output is
byte-identical to the A5 templates. Output: one JSON line on stdout, validated with json.loads.
Exit 2 on bad usage or if any @PLACEHOLDER@ is left.
A value that starts with "-" must be attached with "=", e.g. --arg=--port --arg=18080.
"""
import argparse
import json
import os
import re
import sys


def die(msg):
    print("render-config: " + msg, file=sys.stderr)
    sys.exit(2)

TPL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "workloads", "templates")
SAFE_NAME = re.compile(r"^[A-Za-z0-9._-]{1,128}$")


def member(key, value):
    return "" if value is None else '"%s":%s,' % (key, json.dumps(value, separators=(",", ":")))


def fill(tpl_name, values):
    with open(os.path.join(TPL, tpl_name), encoding="ascii") as f:
        text = f.read().rstrip("\n")
    for k, v in values.items():
        token = "@%s@" % k
        if token not in text:
            die("placeholder %s not in %s" % (token, tpl_name))
        text = text.replace(token, v)
    left = re.findall(r"@[A-Z_]+@", text)
    if left:
        die("unfilled placeholders %s" % left)
    json.loads(text)
    return text


def kv(s, sep):
    if sep not in s:
        raise argparse.ArgumentTypeError("expected X%sY, got %r" % (sep, s))
    a, b = s.split(sep, 1)
    if not a:
        raise argparse.ArgumentTypeError("empty key in %r" % s)
    return a, b


def main():
    ap = argparse.ArgumentParser(prog="render-config.py")
    sub = ap.add_subparsers(dest="kind", required=True)
    p = sub.add_parser("pod")
    p.add_argument("--name", required=True)
    p.add_argument("--hostname", required=True)
    p.add_argument("--network-namespace", type=int, choices=[0, 2, 4], default=0)
    c = sub.add_parser("container")
    c.add_argument("--pod-id", required=True)
    c.add_argument("--name", required=True)
    c.add_argument("--image", required=True)
    c.add_argument("--run-as", required=True)
    c.add_argument("--command", action="append")
    c.add_argument("--arg", action="append")
    c.add_argument("--env", action="append", type=lambda s: kv(s, "="))
    c.add_argument("--mount", action="append", type=lambda s: kv(s, "="))
    c.add_argument("--cpu-affinity")
    a = ap.parse_args()
    if not SAFE_NAME.match(a.name):
        die("unsafe name %r" % a.name)
    if a.kind == "pod":
        if not SAFE_NAME.match(a.hostname):
            die("unsafe hostname %r" % a.hostname)
        print(fill("pod.json.tmpl", {"POD_NAME": a.name, "HOSTNAME": a.hostname, "NETWORK_NAMESPACE": str(a.network_namespace)}))
        return 0
    if not re.match(r"^[0-9a-f]{64}$", a.pod_id):
        die("pod id must be 64 hex characters")
    m = re.match(r"^(\d+)(?::(\d+))?$", a.run_as)
    if not m:
        die("--run-as UID[:GID]")
    uid = m.group(1)
    gid = m.group(2) if m.group(2) is not None else uid
    vals = {
        "POD_ID": a.pod_id,
        "CTR_NAME": a.name,
        "IMAGE_REF": a.image,
        "RUN_AS_USER": str(int(uid)),
        "RUN_AS_GROUP": str(int(gid)),
        "COMMAND_MEMBER": member("command", a.command),
        "ARGS_MEMBER": member("args", a.arg),
        "ENVS_MEMBER": member("envs", [{"key": k, "value": v} for k, v in a.env] if a.env else None),
        "MOUNTS_MEMBER": member("mounts", [{"container_path": k, "host_path": v} for k, v in a.mount] if a.mount else None),
        "RESOURCES_MEMBER": member("resources", {"cpu_affinity": a.cpu_affinity} if a.cpu_affinity is not None else None),
    }
    print(fill("container.json.tmpl", vals))
    return 0


if __name__ == "__main__":
    sys.exit(main())
