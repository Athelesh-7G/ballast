#!/usr/bin/env python3
"""scripts/lib/tamper.py: A11 Task 3.3 helper for scripts/make-tampered.sh. Makes a copy of an image archive with
exactly ONE byte flipped (XOR 0x01) inside file payload data, at a deterministic offset:
  the largest regular-file member of the outer archive (in a docker-save archive: the layer blob); if that member is
  itself an uncompressed tar, the largest regular file inside it, and the byte at its payload start + size // 2;
  otherwise (e.g. a gzip-compressed layer blob, magic 1f8b, as docker save writes it on this host) the byte at the
  member's payload start + size // 2. The record carries the member's first two bytes (outer_magic).
Never a tar header or padding. Ties on size break by member name. The source is only read; the output must not exist.
  tamper.py SRC DST   writes DST and prints one JSON object (offset, members, old/new byte, both digests)."""
import hashlib, json, os, shutil, sys, tarfile


def _largest(members):
    regs = [m for m in members if m.isreg() and m.size > 0]
    if not regs:
        raise ValueError("no regular file with payload")
    return sorted(regs, key=lambda m: (-m.size, m.name))[0]


def locate(path):
    with tarfile.open(path, "r:") as t:
        om = _largest(t.getmembers())
        f = t.extractfile(om)
        magic = f.read(2).hex(); f.seek(0)
        try:
            with tarfile.open(fileobj=f, mode="r:") as inner:
                im = _largest(inner.getmembers())
                return {"outer_member": om.name, "outer_magic": magic, "inner_member": im.name, "inner_size": im.size,
                        "offset": om.offset_data + im.offset_data + im.size // 2}
        except (tarfile.TarError, ValueError):
            return {"outer_member": om.name, "outer_magic": magic, "inner_member": None, "inner_size": None, "offset": om.offset_data + om.size // 2}


def _sha(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def tamper(src, dst):
    if os.path.exists(dst):
        raise FileExistsError(dst)
    if os.path.realpath(src) == os.path.realpath(dst):
        raise ValueError("refusing to tamper in place")
    loc = locate(src)
    pristine = _sha(src)
    shutil.copyfile(src, dst + ".part")
    with open(dst + ".part", "r+b") as f:
        f.seek(loc["offset"]); old = f.read(1)[0]
        f.seek(loc["offset"]); f.write(bytes([old ^ 0x01]))
        f.flush(); os.fsync(f.fileno())
    os.rename(dst + ".part", dst)
    return dict(loc, old_byte=old, new_byte=old ^ 0x01, pristine_sha256=pristine, tampered_sha256=_sha(dst),
                source=src, output=dst, bytes=os.path.getsize(dst))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: tamper.py SRC DST")
    print(json.dumps(tamper(sys.argv[1], sys.argv[2]), sort_keys=True))
