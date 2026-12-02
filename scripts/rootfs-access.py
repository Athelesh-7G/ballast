#!/usr/bin/env python3
"""rootfs-access.py: can a given uid/gid reach each required path in a container image rootfs? (A7)

  scripts/rootfs-access.py ARCHIVE UID GID PATH [PATH...]

ARCHIVE is a `docker save` archive with exactly one layer (as built by build-container-image.sh).
The layer tar is read directly (no extraction, so ownership and modes are the archive's own values,
not the host's). For every PATH it walks each component from "/" down, printing owner:group and
mode, and whether UID/GID may traverse it (directories need x for the applicable class) and, for
the final component, read and execute it. A symlink is printed with its target and followed
(absolute targets resolved inside the rootfs; a target absent from the rootfs is reported as
DANGLING with the note that it could only resolve through something outside the image). Class
selection follows POSIX: owner bits if uid matches the owner, else group bits if gid matches, else
other bits (uid 0 is treated as root: traverse/read always allowed, execute needs any x bit).
Supplementary groups are not modelled (the container config sets one group). Exit 0 when every
path is fully accessible, 1 otherwise, 2 on bad usage.
"""
import json
import posixpath
import stat
import sys
import tarfile


def load(archive):
    with tarfile.open(archive) as t:
        man = json.load(t.extractfile("manifest.json"))
        layers = man[0]["Layers"]
        if len(layers) != 1:
            sys.exit("rootfs-access: expected one layer, got %d" % len(layers))
        import io
        data = t.extractfile(layers[0]).read()
    ents = {}
    with tarfile.open(fileobj=io.BytesIO(data)) as lt:
        for m in lt.getmembers():
            name = "/" + m.name.lstrip("./").rstrip("/") if m.name not in (".", "./") else "/"
            ents[name] = m
    return ents


def allowed(m, uid, gid, want):
    mode = m.mode
    if uid == 0:
        return want != "x" or bool(mode & 0o111) or m.isdir()
    if uid == m.uid:
        bits = (mode >> 6) & 7
    elif gid == m.gid:
        bits = (mode >> 3) & 7
    else:
        bits = mode & 7
    return bool(bits & {"r": 4, "w": 2, "x": 1}[want])


def describe(m):
    kind = "dir" if m.isdir() else "symlink" if m.issym() else "file" if m.isfile() else "other"
    return "%s %d:%d %s" % (kind, m.uid, m.gid, stat.filemode(m.mode | (stat.S_IFDIR if m.isdir() else stat.S_IFLNK if m.issym() else stat.S_IFREG))[1:])


def check(ents, uid, gid, path, depth=0):
    ok = True
    parts = [p for p in path.split("/") if p]
    cur = "/"
    rows = []
    m = ents.get("/")
    if m is None:
        rows.append(("/", "ABSENT (no root entry in the layer)", "no"))
        return False, rows
    trav = allowed(m, uid, gid, "x")
    rows.append(("/", describe(m), "traverse=%s" % ("yes" if trav else "NO")))
    ok &= trav
    for i, p in enumerate(parts):
        cur = posixpath.join(cur, p)
        m = ents.get(cur)
        last = i == len(parts) - 1
        if m is None:
            rows.append((cur, "ABSENT from the image rootfs", "no"))
            return False, rows
        if m.issym():
            tgt = m.linkname
            res = tgt if tgt.startswith("/") else posixpath.normpath(posixpath.join(posixpath.dirname(cur), tgt))
            present = res in ents
            rows.append((cur, describe(m) + " -> " + tgt, "follows to %s (%s)" % (res, "present" if present else "DANGLING inside the image")))
            if depth > 8:
                return False, rows + [(cur, "symlink loop", "no")]
            rest = "/".join(parts[i + 1:])
            sub_ok, sub = check(ents, uid, gid, posixpath.join(res, rest) if rest else res, depth + 1)
            return ok and sub_ok, rows + [("  " + a, b, c) for a, b, c in sub]
        if last:
            r = allowed(m, uid, gid, "r")
            x = allowed(m, uid, gid, "x")
            rows.append((cur, describe(m), "read=%s exec=%s" % ("yes" if r else "NO", "yes" if x else "NO")))
            ok &= r and (x or m.isdir())
        else:
            if not m.isdir():
                rows.append((cur, describe(m), "NOT A DIRECTORY"))
                return False, rows
            t = allowed(m, uid, gid, "x")
            rows.append((cur, describe(m), "traverse=%s" % ("yes" if t else "NO")))
            ok &= t
    return ok, rows


def main():
    if len(sys.argv) < 5:
        print(__doc__.strip().splitlines()[2], file=sys.stderr)
        return 2
    archive, uid, gid, paths = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4:]
    ents = load(archive)
    print("# rootfs-access archive=%s uid=%d gid=%d entries=%d" % (posixpath.basename(archive), uid, gid, len(ents)))
    all_ok = True
    for p in paths:
        ok, rows = check(ents, uid, gid, p)
        all_ok &= ok
        print("== %s : %s" % (p, "ACCESSIBLE" if ok else "NOT ACCESSIBLE"))
        for a, b, c in rows:
            print("   %-34s %-40s %s" % (a, b, c))
    print("RESULT %s" % ("all accessible" if all_ok else "SOME PATH NOT ACCESSIBLE"))
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
