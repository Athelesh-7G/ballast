#!/usr/bin/env python3
"""scripts/lib/a11-docs/render-candidates.py IN OUT: A11 update of docs/CANDIDATES.md (Prompt 17 Task 3). Keeps the A9
part up to the "**Cache:**" paragraph, adds the A11 rows to the version table and replaces the tail with the A11
definitions (user-decided, Prompt 17) and the v1/v2 formats. Sizes and digests come from the reference files written by
scripts/test-candidates.sh (build/host-candidates/ref-v{1,2}-cache.dat); run that first. Run from the repo root."""
import hashlib, importlib.util, os, sys

R = "build/host-candidates"
spec = importlib.util.spec_from_file_location("cc", "scripts/lib/candidate-configs.py")
CC = importlib.util.module_from_spec(spec); spec.loader.exec_module(CC)
src, dst = sys.argv[1], sys.argv[2]
lines = open(src).read().split("\n")
v1 = open(os.path.join(R, "ref-v1-cache.dat"), "rb").read(); v2 = open(os.path.join(R, "ref-v2-cache.dat"), "rb").read()
h = lambda b: hashlib.sha256(b).hexdigest()
_seedline = v1.split(b"\n")[1].decode().split()   # "seed 0x... records N" (from the reference file itself)
CC_SEED, CC_N = _seedline[1][2:], int(_seedline[3])
cut = next(i for i, l in enumerate(lines) if l.startswith("**Cache:**"))
head = lines[:cut]
head = [l.replace("Generated from `scripts/lib/a9-docs/render.py`.", "Generated from `scripts/lib/a9-docs/render.py` (A9) and `scripts/lib/a11-docs/render-candidates.py` (A11).")
        .replace("host tests `tests/candidates/test_ta_logic.c`)", "host tests `tests/candidates/test_ta_logic.c`, `tests/candidates/test_ta_a11.c`)") for l in head]
last_row = max(i for i, l in enumerate(head) if l.startswith("| 1.5.0-rc3"))
desc = {"150rc4": "no (declared fault: abort at start)", "150rc5": "no (declared fault: never ready)", "200": "no (data version 2)"}
rows = [f"| {CC.VARIANTS[v]['tag']} | `{CC.image_ref(v)}` | {desc[v]} | — | {', '.join(CC.VARIANTS[v]['masks'])} |" for v in CC.A11_VARIANTS]
head = head[:last_row + 1] + rows + head[last_row + 1:]
tail = [
 "**Cache (A11 v1 format):** on start 1.4.0 and 1.5.x create `<TA_DATA_BASE or /data>/telematics/v1/cache.dat` if absent (O_EXCL, written then fsync'd); "
 "failures are logged and reported in /health, never worked around. The content is the deterministic v1 cache below, identical from every version "
 f"(A9 builds wrote one text line naming the version; A11 replaced it so a checksum comparison is meaningful). Reference: {len(v1)} bytes, sha256 `{h(v1)}`.",
 "",
 "| format | layout (one record per line, `\\n` line ends) |", "|---|---|",
 f"| v1 | `TELEMATICS-CACHE v1`; `seed 0x{CC_SEED} records {CC_N}`; {CC_N} records `NNNN XXXXXXXXXXXXXXXX` (index `%04d`, value `%016llx` from xorshift64 (13, 7, 17) seeded with the seed); `end crc32 HHHHHHHH` (CRC-32/IEEE of every byte before that line) |",
 f"| v2 | `TELEMATICS-CACHE v2`; `records {CC_N} source v1 crc32 HHHHHHHH` (CRC-32 of the whole v1 file); {CC_N} records `<v1 record> CCCCCCCC` (CRC-32 of the 21-byte v1 record). Reference: {len(v2)} bytes, sha256 `{h(v2)}` |",
 "",
 "The reference files come from `workloads/telematics-agent/tools/ta_cachegen.c` (host; `scripts/test-candidates.sh`); the CRCs were cross-checked with Python `zlib.crc32`.",
 "",
 "**A11 variants (definitions decided by the user, Prompt 17; implemented exactly):**",
 "",
 "- **1.5.0-rc4:** after logging one fatal line (`ev=fatal reason=declared_test_fault_rc4 action=abort version=1.5.0-rc4`), the process terminates abnormally by `abort()` at startup, before it serves any request (and before the cache step). Deterministic; no timing dependence. Decision function `ta_start_action` (host-tested).",
 "- **1.5.0-rc5:** the process runs and listens; `GET /version` works, but `GET /health` always returns 503 with `{\"ready\":false,\"reason\":\"not_ready\"}`; it never becomes ready (`ta_http_route_ready`, host-tested). It keeps the 1.5.0 cache step.",
 "- **2.0.0:** on start it reads the v1 cache `/data/telematics/v1/cache.dat` (opened `O_RDONLY` only; it never writes to or deletes anything under v1 and has no v1 cache step). If `/data/telematics/v2/` does not exist it writes the converted cache to `/data/telematics/v2.tmp/cache.dat`, fsyncs the file and the directory, renames `v2.tmp` to `v2` and fsyncs `/data/telematics/`; an interrupted migration never leaves a partial `v2`, and the next start removes a leftover `v2.tmp` and redoes the conversion. If `v2` already exists it does nothing (idempotent). A malformed v1 (format or checksum) fails the migration without creating `v2`. `/health` reports `\"data\":{\"data_version\":2,\"state\":none|migrated|already_present|failed,\"errno\":N,\"where\":...,\"v2_bytes\":N,\"dir_fsync_errno\":N}` (`ta_migrate`, host-tested including interruption after each step; a directory fsync the platform refuses is reported in `dir_fsync_errno` and does not fail the migration).",
 "- All candidates: uid 10, FIFO ≤ 63 (no worker in rc4, rc5, 2.0.0), placement only from the container hex mask (0x8 in the test configs), port 18080, `/health` and `/version`, single process.",
 "",
 "**Images:** rc4, rc5 and 2.0.0 are new lock entries. 1.4.0 and 1.5.0 were rebuilt for the v1 format (`scripts/build-candidates.sh --rebuild-stale`; the A9 archives are kept in the ignored `build/images/old/`). rc2 and rc3 stay pinned at their A9 build (reported STALE by `scripts/build-candidates.sh`: they still write the A9 one-line cache; they are not used in the migration tests).",
 "",
 "**Target status (A11):** rc4 and rc5 were validated on the target (`results/qnx/a11/summary.md`). The 2.0.0 migration was not run on the target: a persistent candidate data directory is not available yet (P-A9-1 OPEN after the A11 same-path mount retest failed); its properties are host-tested only.",
 "",
 "**Tampered archive:** `scripts/make-tampered.sh` copies the built 1.5.0 archive to `build/` and flips exactly one byte inside file payload data at a deterministic, recorded offset; it is never imported or started (the manifest check fails it against the pristine digest).",
 ""]
open(dst, "w").write("\n".join(head + tail))
