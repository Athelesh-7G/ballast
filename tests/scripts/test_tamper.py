#!/usr/bin/env python3
"""Tests of scripts/lib/tamper.py (A11 Task 3.3): one byte flipped (XOR 0x01) at a deterministic offset inside FILE
PAYLOAD data: the middle byte of the largest regular file inside the largest regular-file member of the outer archive
when that member is itself a tar (a docker-save layer), never a tar header or padding; exactly one byte differs; the
digest changes; the source is untouched; an existing output is never overwritten; same input -> same offset."""
import hashlib, importlib.util, io, os, sys, tarfile, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("tp", os.path.join(HERE, "../../scripts/lib/tamper.py"))
T = importlib.util.module_from_spec(spec); spec.loader.exec_module(T)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def add(t, name, data):
    i = tarfile.TarInfo(name); i.size = len(data); i.mtime = 0
    t.addfile(i, io.BytesIO(data))


def mk(path):
    inner = io.BytesIO()
    with tarfile.open(fileobj=inner, mode="w", format=tarfile.GNU_FORMAT) as t:
        add(t, "small", b"s" * 100); add(t, "proc/boot/libbig.so", bytes(range(256)) * 40); add(t, "telematics_agent", b"x" * 3000)
    with tarfile.open(path, "w", format=tarfile.GNU_FORMAT) as t:
        add(t, "manifest.json", b'{"m":1}' * 10); add(t, "blobs/sha256/layer", inner.getvalue()); add(t, "blobs/sha256/config", b"{}" * 50)


sha = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()
with tempfile.TemporaryDirectory() as d:
    src = os.path.join(d, "a.tar"); mk(src); s0 = sha(src)
    loc = T.locate(src)
    check("targets_largest_inner_file", loc["outer_member"] == "blobs/sha256/layer" and loc["inner_member"] == "proc/boot/libbig.so")
    with tarfile.open(src) as t:
        om = t.getmember("blobs/sha256/layer")
        inner = tarfile.open(fileobj=t.extractfile(om)); im = inner.getmember("proc/boot/libbig.so")
        lo = om.offset_data + im.offset_data
    check("offset_inside_payload", lo <= loc["offset"] < lo + im.size and loc["offset"] == lo + im.size // 2)
    check("deterministic_offset", T.locate(src)["offset"] == loc["offset"])
    dst = os.path.join(d, "t.tar")
    r = T.tamper(src, dst)
    a, b = open(src, "rb").read(), open(dst, "rb").read()
    diff = [i for i in range(len(a)) if a[i] != b[i]]
    check("exactly_one_byte_differs", len(a) == len(b) and diff == [loc["offset"]])
    check("old_new_recorded", r["old_byte"] == a[loc["offset"]] and r["new_byte"] == b[loc["offset"]] and r["new_byte"] == r["old_byte"] ^ 1)
    check("digests", r["pristine_sha256"] == s0 and r["tampered_sha256"] == sha(dst) and r["tampered_sha256"] != s0)
    check("source_untouched", sha(src) == s0)
    try:
        T.tamper(src, dst); ok = False
    except FileExistsError:
        ok = True
    check("never_overwrites_output", ok and sha(dst) == r["tampered_sha256"])
    try:
        T.tamper(src, src); ok = False
    except (FileExistsError, ValueError):
        ok = True
    check("refuses_in_place", ok and sha(src) == s0)
    plain = os.path.join(d, "plain.tar")
    with tarfile.open(plain, "w", format=tarfile.GNU_FORMAT) as t:
        add(t, "a", b"a" * 10); add(t, "b", b"b" * 500)
    lp = T.locate(plain)
    check("non_tar_member_uses_outer_payload", lp["outer_member"] == "b" and lp["inner_member"] is None)
    import gzip
    gz = os.path.join(d, "gz.tar")
    with tarfile.open(gz, "w", format=tarfile.GNU_FORMAT) as t:
        inner = io.BytesIO()
        with tarfile.open(fileobj=inner, mode="w") as it:
            add(it, "bin", os.urandom(4000))
        add(t, "blobs/sha256/layer", gzip.compress(inner.getvalue(), mtime=0)); add(t, "m.json", b"{}")
    lg = T.locate(gz)
    with tarfile.open(gz) as t:
        om = t.getmember("blobs/sha256/layer")
    check("gzip_layer_uses_member_payload_middle", lg["inner_member"] is None and lg["outer_magic"] == "1f8b" and lg["offset"] == om.offset_data + om.size // 2)
    empty = os.path.join(d, "empty.tar")
    with tarfile.open(empty, "w") as t:
        pass
    try:
        T.locate(empty); ok = False
    except ValueError:
        ok = True
    check("refuses_archive_without_payload", ok)
print(f"tests/scripts/test_tamper.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
