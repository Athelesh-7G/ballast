#!/usr/bin/env python3
"""B2 Task 5: independent known-answer values for parse/tests/test_journal.c (docs/JOURNAL_FORMAT.md J-12, J-14).

Reads the core_config_t / core_profile_t field order from core/include/ballast_core.h and the SPEC §14.2 values of
th_cfg(), th_mirror() and th_lka() from core/tests/th.c, then prints CRC-32C and FNV-1a 64 check values and the
configuration digests the C test asserts. Usage: tests/scripts/journal_digest_kat.py (no arguments)."""
import os, re, struct

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def fnv1a64(data, h=0xcbf29ce484222325):
    for b in data:
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def crc32c(data):
    c = 0xFFFFFFFF
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ (0x82F63B78 if c & 1 else 0)
    return c ^ 0xFFFFFFFF


def fields(hdr, typename):
    body = re.search(r"typedef struct \{([^{}]*)\}\s*" + typename + ";", hdr).group(1)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    out = []
    for decl in body.split(";"):
        decl = decl.strip()
        if decl:
            assert decl.startswith("uint32_t "), decl
            out += [x.strip() for x in decl[len("uint32_t "):].split(",")]
    return out


def values(th, fn):
    body = re.search(fn + r"\(void\)\s*\{(.*?)\n\}", th, re.S).group(1)
    out = {}
    for k, rhs in re.findall(r"\b\w\.(\w+)\s*=\s*([^;]+);", body):
        expr = re.sub(r"\b(0x[0-9A-Fa-f]+|\d+)[uU]?\b", r"\1", rhs.strip())
        assert re.fullmatch(r"[0-9A-Fa-fx()<|\s]+", expr), (fn, k, rhs)  # integers, <<, |, parentheses only
        out[k] = eval(expr, {"__builtins__": {}})
    return out


def digest(cfg_f, cfg_v, prof_f, profs):
    b = b"".join(struct.pack("<I", cfg_v.get(f, 0)) for f in cfg_f) + struct.pack("<I", len(profs))
    for p in profs:
        b += b"".join(struct.pack("<I", p.get(f, 0)) for f in prof_f)
    return fnv1a64(b)


hdr = open(os.path.join(REPO, "core/include/ballast_core.h")).read()
th = open(os.path.join(REPO, "core/tests/th.c")).read()
cf, pf = fields(hdr, "core_config_t"), fields(hdr, "core_profile_t")
assert len(cf) == 16 and len(pf) == 13, (len(cf), len(pf))
cv, mir, lka = values(th, "th_cfg"), values(th, "th_mirror"), values(th, "th_lka")
for name, v, ff in (("th_cfg", cv, cf), ("th_mirror", mir, pf), ("th_lka", lka, pf)):
    extra = [k for k in v if k not in ff]
    assert not extra, (name, extra)
    print(f"{name}: {len(v)} fields set, defaulted to 0 by memset: {[f for f in ff if f not in v] or 'none'}")
print(f"crc32c('123456789') = 0x{crc32c(b'123456789'):08X}")
print(f"fnv1a64('') = 0x{fnv1a64(b''):016x}")
print(f"fnv1a64('a') = 0x{fnv1a64(b'a'):016x}")
print(f"digest(th_cfg, nfn 0) = 0x{digest(cf, cv, pf, []):016x}")
print(f"digest(th_cfg, [th_mirror]) = 0x{digest(cf, cv, pf, [mir]):016x}")
print(f"digest(th_cfg, [th_lka, th_mirror]) = 0x{digest(cf, cv, pf, [lka, mir]):016x}")
