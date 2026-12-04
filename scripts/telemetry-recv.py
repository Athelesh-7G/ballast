#!/usr/bin/env python3
"""scripts/telemetry-recv.py --out DIR --port P --duration-s S [--idle-timeout-s 5]: host receiver of ballast-telemetry
(A10 Task 5). Listens ONLY on the IPv4 address of the host-only bridge br0 (the QEMU network of the existing scripts,
read with `ip -4 -o addr show br0`; refuses if br0 has none), accepts the guest's connection (and reconnects), writes
every line to DIR/telemetry.jsonl (DIR under results/raw/, ignored by git) and validates it with scripts/lib/telerecv.py.
Stops after --duration-s, or --idle-timeout-s after the last connection closed with no new one. Writes DIR/recv-summary.json
and prints it. Exit 0 if no contract violation, 1 otherwise."""
import argparse, json, os, select, socket, subprocess, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "lib"))
import telerecv  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True); ap.add_argument("--port", type=int, required=True)
ap.add_argument("--duration-s", type=float, required=True); ap.add_argument("--idle-timeout-s", type=float, default=5.0)
ap.add_argument("--ready-file", help="written once listening (for the run script)")
a = ap.parse_args()
r = subprocess.run(["ip", "-4", "-o", "addr", "show", "br0"], capture_output=True, text=True)
addr = next((w.split("/")[0] for w in r.stdout.split() if w.count(".") == 3 and "/" in w), None)
if not addr:
    sys.exit("telemetry-recv: br0 has no IPv4 address; refusing to listen elsewhere")
os.makedirs(a.out, exist_ok=True)
srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind((addr, a.port)); srv.listen(2); srv.setblocking(False)
if a.ready_file:
    open(a.ready_file, "w").write(f"{addr}:{a.port}\n")
v = telerecv.Validator()
out = open(os.path.join(a.out, "telemetry.jsonl"), "w")
conns, bufs, nconn, closed_at = [], {}, 0, None
end = time.monotonic() + a.duration_s
while True:
    now = time.monotonic()
    if now >= end:
        break
    if not conns and closed_at is not None and now - closed_at >= a.idle_timeout_s:
        break
    rl, _, _ = select.select([srv] + conns, [], [], 0.2)
    for s in rl:
        if s is srv:
            c, _ = srv.accept(); c.setblocking(False); conns.append(c); bufs[c] = b""; nconn += 1; closed_at = None
            continue
        try:
            data = s.recv(1 << 16)
        except BlockingIOError:
            continue
        if not data:
            conns.remove(s); s.close(); closed_at = time.monotonic(); continue
        bufs[s] += data
        *lines, bufs[s] = bufs[s].split(b"\n")
        for ln in lines:
            t = ln.decode("utf-8", "replace")
            out.write(t + "\n"); v.line(t)
out.close()
srv.close()
summ = dict(v.summary(), listen=f"{addr}:{a.port}", connections=nconn, partial_line_bytes_left=sum(len(b) for b in bufs.values()))
json.dump(summ, open(os.path.join(a.out, "recv-summary.json"), "w"), indent=1, sort_keys=True)
print(json.dumps({k: summ[k] for k in ("listen", "connections", "records", "violations_total", "boot_ids")}, sort_keys=True))
sys.exit(0 if summ["violations_total"] == 0 else 1)
