# Ballast manifest format (B2)

Status: specification for the manifest parser in `parse/` (B2 Task 4). Source: plan §3.4 (the update manifest; its
field names are `[ASSUMPTION]` in the plan), the templates in `config/manifests/` and the checker
`scripts/lib/manifest_check.py` (A10/A11), which this document must agree with or explicitly differ from (§9). Every
rule has an ID `M-n`; `docs/TRACE.md` maps each rule to one positive and one negative test. Evidence class: E-H.

**Fail closed.** The parser accepts a strict subset of JSON (RFC 8259) that is just large enough for plan §3.4.
Anything this document does not explicitly allow is rejected with a specific error code and the byte offset where
the parser detected it. There is no "lenient" mode.

## 1. Interface (pure C11)

`int mf_parse(const uint8_t *buf, size_t len, uint32_t allowed_cpu_mask, mf_manifest_t *out, size_t *err_off)`
returns `MF_OK` or one error code of §8; `*err_off` receives the byte offset of the error (or `len` for an error
detected at the end).

- **M-1** Purity: no allocation, no I/O, no global or static mutable state, no floating point, no recursion deeper than
  the depth limit (M-7); work is `O(len)`; every output buffer has a fixed size. Same contract as the core (SPEC §1),
  checked by `scripts/check-core-purity.sh`. On any error `*out` is fully zeroed, so a caller can never use a
  half-filled manifest.
- **M-2** `allowed_cpu_mask` is the system-level allowed candidate CPU set that the caller reads from
  `config/functions.json` (`allowed_candidate_cpus`, A11 decision `{1, 3}`, mask `0xA`); the parser does no file I/O.

## 2. Input size and encoding

- **M-3** Size: `1 ≤ len ≤ MF_INPUT_MAX = 4096` bytes `[ASSUMPTION]` (the largest template is 1071 bytes, about a
  quarter of the limit). `len = 0` → `MF_E_EMPTY`; `len > 4096` → `MF_E_TOO_LONG` (offset 4096). The limit bounds the
  work and the fuzz inputs.
- **M-4** Encoding: ASCII only. A byte `≥ 0x80` → `MF_E_NON_ASCII` (this refuses invalid UTF-8 **and** valid non-ASCII
  UTF-8; no field of §3.4 needs non-ASCII text). A control byte (`0x00 … 0x1F` other than TAB `0x09`, LF `0x0A`, CR
  `0x0D`, and `0x7F`) anywhere → `MF_E_CTRL`. A byte-order mark is non-ASCII and is refused.

## 3. Grammar (the accepted JSON subset)

```
manifest = ws object ws                       ; nothing else after it (M-6)
value    = object / array / string / uint
object   = "{" ws [ member *( ws "," ws member ) ] ws "}"
member   = string ws ":" ws value
array    = "[" ws [ value *( ws "," ws value ) ] ws "]"
string   = %x22 *( %x20-21 / %x23-5B / %x5D-7E ) %x22   ; printable ASCII, no '"', no '\'
uint     = "0" / ( %x31-39 *DIGIT )                      ; no sign, no fraction, no exponent, no leading zero
ws       = *( %x20 / %x09 / %x0A / %x0D )
```

- **M-5** Only the forms above. `true`, `false`, `null`, `NaN`, `Infinity` → `MF_E_LITERAL`; a `-`, `.`, `e` or `E` in a
  number, or a leading zero (`01`) → `MF_E_NUM`; a backslash inside a string → `MF_E_ESCAPE`; any other deviation from
  the grammar (missing `:` or `,`, a trailing comma, an unclosed string, a bare word) → `MF_E_SYNTAX`.
- **M-6** The top-level value is an object; after it only `ws` may follow. Anything else after it → `MF_E_TRAILING`
  (offset of the first such byte). A top-level value that is not an object → `MF_E_TYPE`.
- **M-7** Nesting depth ≤ `MF_DEPTH_MAX = 3` (the top-level object is depth 1; `placement.security_context` and the
  arrays of `requires` / `placement` / `policy` are depth 3). Opening a fourth level → `MF_E_DEPTH`.
- **M-8** Strings: at most `MF_STR_MAX = 127` bytes between the quotes `[ASSUMPTION]` (the longest template value is the
  64-character `sha256`; `image_ref` is at most 39) → else `MF_E_STR_LONG`. Keys follow the same rule.
- **M-9** Numbers: value `≤ 2^32 − 1`, else `MF_E_NUM_RANGE` (the per-field ranges of M-14 are checked after that).
- **M-10** Arrays: at most `MF_ARRAY_MAX = 4` elements `[ASSUMPTION]` (the guest has 4 CPUs; the other arrays have at most
  2 legal values) → else `MF_E_ARRAY_LONG`.

## 4. Keys

- **M-11** Duplicate key: a key that already appeared in the same object → `MF_E_DUP_KEY` (offset of the second key).
  JSON leaves duplicate names undefined (RFC 8259 §4: names SHOULD be unique); fail closed.
- **M-12** Exact key sets (the same sets as `manifest_check.py` `KEYS`, which are the plan §3.4 names): a key not in its
  object's set → `MF_E_UNKNOWN_KEY` (offset of the key); a key of the set that is absent when the object closes →
  `MF_E_MISSING_KEY` (offset of the closing `}`).

| Object | Keys |
|---|---|
| top level | `update_id, service, version, package, target, requires, placement, readiness, policy` |
| `version` | `from, to` |
| `package` | `file, sha256, image_ref` |
| `target` | `ecu_id, arch, qnx, baseline` |
| `requires` | `running_version, vehicle_mode` |
| `placement` | `cpu_affinity, priority_cap, security_context` |
| `security_context` | `run_as_user, run_as_group` |
| `readiness` | `port, path, probe_timeout_ms, readiness_timeout_s` |
| `policy` | `window_ms, precondition_timeout_s, precondition_recheck, hold_down_s, rollback_window_s, evidence_timeout_s, watch_evidence_timeout_s` |

## 5. Field types and values

- **M-13** Type of every field (the types of the plan §3.4 example): a value of another type → `MF_E_TYPE`.

| Field | Type | Rule |
|---|---|---|
| `update_id`, `service`, `version.from`, `version.to`, `package.image_ref`, `target.*`, `requires.running_version` | string | non-empty (M-15) |
| `package.file`, `package.sha256` | string | M-19 |
| `requires.vehicle_mode` | array of strings | M-16 |
| `placement.cpu_affinity` | array of uints | M-17 |
| `placement.priority_cap` | uint | `1 … 60` (M-14) |
| `placement.security_context.run_as_user`, `run_as_group` | uint | M-18 |
| `readiness.port` | uint | `1 … 65535` |
| `readiness.path` | string | M-20 |
| `readiness.probe_timeout_ms`, `policy.window_ms` | uint | `1 … 1000000000` (SPEC §2 `*_ms`) |
| `readiness.readiness_timeout_s`, `policy.precondition_timeout_s`, `policy.evidence_timeout_s`, `policy.watch_evidence_timeout_s` | uint | `1 … 1000000` (SPEC §2) |
| `policy.hold_down_s`, `policy.rollback_window_s` | uint | `0 … 1000000` (SPEC §2) |
| `policy.precondition_recheck` | array of strings | M-16 |

- **M-14** Ranges as in the table → else `MF_E_RANGE`. `priority_cap` `1 … 60`: plan §5.2 "60 for this deployment" and
  `manifest_check.py`; the core's own wider validity range (SPEC §3.3, `1 … 255`) still applies after conversion.
  `port` `1 … 65535` is the TCP port range `[ASSUMPTION]`.
- **M-15** Every string field is non-empty → else `MF_E_EMPTY_STR`. Version strings and ids are otherwise opaque: the
  parser does not interpret `1.5.0-rc2` (the core compares numeric ids, SPEC §3.3; conversion is M-22).
- **M-16** `requires.vehicle_mode`: 1 or 2 elements, each `PARKED` or `DRIVE`, no repeat → else `MF_E_MODE`.
  `policy.precondition_recheck`: 0, 1 or 2 elements, each `START` or `PROMOTE`, no repeat → else `MF_E_RECHECK`.
- **M-17** `placement.cpu_affinity`: a list of CPU numbers, never a mask (plan §3.4); exactly **one** element (A10 review
  decision, revision-list item 15: a multi-CPU list is refused) whose bit is in `allowed_cpu_mask` → else `MF_E_CPU`.
- **M-18** `run_as_user = run_as_group = 10` (plan §5.2: candidates are always non-root with `run_as_user` 10;
  `manifest_check.py`) → else `MF_E_RUN_AS`.
- **M-19** `package`: either both placeholders (`file = "@PACKAGE_FILE@"` and `sha256 = "@PACKAGE_SHA256@"`, the
  committed templates, `config/manifests/README.md`) or a filled pair: `file` ends in `.tar` and contains no `/`, and
  `sha256` is exactly 64 lowercase hex characters → else `MF_E_PACKAGE`. The parser does not hash anything; the
  digest comparison is the adapter's CHECK (SPEC §4 `CHECK digest_ok`).
- **M-20** `readiness.path` starts with `/` `[ASSUMPTION]` (an HTTP request path; plan §3.4 shows `/health`) → else
  `MF_E_PATH`.
- **M-21** Migration releases (plan §3.4 "vehicle modes per update class", scenario 13; `manifest_check.py`
  `MIGRATIONS`): if `version.to` is `2.0.0`, then `version.from` and `requires.running_version` are `1.4.0` and
  `vehicle_mode` is exactly `["PARKED"]` → else `MF_E_MIGRATION` (offset: the end of the input, because the rule
  relates fields that may appear in any order).

## 6. Output and conversion to the core manifest

- **M-22** `mf_manifest_t` holds every field: strings in fixed `MF_STR_MAX + 1` buffers (NUL-terminated), numbers as
  `uint32_t`, `vehicle_mode` as the SPEC §3.1 mode mask (`PARKED` → `2`, `DRIVE` → `4`), `precondition_recheck` as
  the stage mask (`START` → `1`, `PROMOTE` → `2`), `cpu_affinity` as the CPU number. `mf_to_core(m, ids, n_ids,
  &core_manifest)` converts it to `core_manifest_t` (SPEC §3.3): every string the core needs as a numeric id
  (`update_id`, `version.from`, `version.to`, `requires.running_version`) is looked up in a caller-provided table of
  `(string, id)` pairs; a string not in the table → `MF_E_ID` (fail closed, never a default id). Every other field is
  copied. The core's `core_manifest_valid` still runs on the result (relations with the profiles and the
  configuration, SPEC §3.3, T-02): the parser checks the format, the core checks the policy relations.
- **M-23** `mf_recheck(m, allowed_cpu_mask)` re-validates an accepted `mf_manifest_t` against M-14 … M-21 without the
  text (the fuzz oracle of Task 6: every accepted input must re-validate).

## 7. Order of checks

The parser makes one pass. The first error in byte order wins, with this precedence at one byte: M-3 (size) is
checked before anything else; M-4 (encoding) at each byte before the grammar; then M-5 … M-12 as the grammar
reaches them; then M-13 … M-20 when a value is complete; M-12 `MISSING_KEY` when its object closes; M-6 `TRAILING` after
the top-level object; M-21 last.

## 8. Error codes

| Code | Rule | Class (for the differential check, §10) |
|---|---|---|
| `MF_OK = 0` | — | accept |
| `MF_E_EMPTY`, `MF_E_TOO_LONG` | M-3 | SIZE |
| `MF_E_NON_ASCII`, `MF_E_CTRL` | M-4 | ENCODING |
| `MF_E_SYNTAX`, `MF_E_LITERAL`, `MF_E_NUM`, `MF_E_ESCAPE`, `MF_E_TRAILING` | M-5, M-6 | SYNTAX |
| `MF_E_DEPTH`, `MF_E_TYPE` | M-7, M-13 | TYPE |
| `MF_E_STR_LONG`, `MF_E_NUM_RANGE`, `MF_E_ARRAY_LONG` | M-8 … M-10 | LIMIT |
| `MF_E_DUP_KEY`, `MF_E_UNKNOWN_KEY`, `MF_E_MISSING_KEY` | M-11, M-12 | KEY |
| `MF_E_RANGE` | M-14 | RANGE (`priority_cap`: CAP) |
| `MF_E_EMPTY_STR`, `MF_E_PATH`, `MF_E_RECHECK` | M-15, M-20, M-16 | VALUE |
| `MF_E_MODE` | M-16 | MODE |
| `MF_E_CPU` | M-17 | CPU |
| `MF_E_RUN_AS` | M-18 | RUN_AS |
| `MF_E_PACKAGE` | M-19 | PACKAGE |
| `MF_E_MIGRATION` | M-21 | MIGRATION |
| `MF_E_ID`, `MF_E_ARG` | M-22, NULL argument | (conversion and API, not parsing) |

## 9. Differences from `scripts/lib/manifest_check.py`

`manifest_check.py` parses with Python's `json.load` and then checks the key sets, the placement, the security
context, `vehicle_mode`, the migration rule and the package fields. It does **not** check the types or ranges of the
other fields. The C parser is therefore **stricter** in the rows below and never looser; a C accept with a Python
reject would be a parser bug (or a gap in this document) and is a failure of the differential check.

| # | Input class | `manifest_check.py` | C parser | Plan | Decision |
|---|---|---|---|---|---|
| P-D1 | duplicate key | accepts; the last value wins (`json.load`) | `DUP_KEY` (M-11) | silent | C stricter: fail closed. The plan does not contradict Python, so no proposal |
| P-D2 | non-ASCII text (valid UTF-8) in an unchecked string | accepts | `NON_ASCII` (M-4) | silent | C stricter; no §3.4 field needs it |
| P-D3 | escape sequences (`\"`, `A`) | accepts | `ESCAPE` (M-5) | silent | C stricter; no §3.4 value needs escapes |
| P-D4 | a string over 127 bytes in an unchecked field | accepts | `STR_LONG` (M-8) | silent | C stricter: fixed buffers |
| P-D5 | input over 4096 bytes | accepts | `TOO_LONG` (M-3) | silent | C stricter: bounded work |
| P-D6 | an unchecked field of another type (`service: 5`, `window_ms: "1000"`, an object or list where a scalar belongs) | accepts | `TYPE` / `DEPTH` (M-13, M-7) | §3.4 example types | plan wins (types of the example) |
| P-D7 | an unchecked number out of its SPEC §2 range (`readiness_timeout_s: 0`, `window_ms: 0`, `port: 0` or `70000`, `probe_timeout_ms: 0`, `evidence_timeout_s: 0`) or above `2^32 − 1` | accepts | `RANGE` / `NUM_RANGE` (M-14, M-9) | SPEC §2 ranges, plan §3.4 | plan/SPEC wins |
| P-D8 | negative, fractional or exponent numbers, `true` / `false` / `null` / `NaN` in unchecked fields | accepts | `NUM` / `LITERAL` (M-5) | silent | C stricter |
| P-D9 | `precondition_recheck` contents (an unknown stage, a repeat, a non-list) | accepts | `RECHECK` / `TYPE` (M-16) | §3.4 `["START", "PROMOTE"]` | plan wins (the stage names of the example) |
| P-D10 | an empty string (`service: ""`, `version.from: ""`) | accepts | `EMPTY_STR` (M-15) | silent | C stricter |
| P-D11 | `readiness.path` not starting with `/` | accepts | `PATH` (M-20) | §3.4 `/health` | C stricter `[ASSUMPTION]` |
| P-D12 | an array longer than 4 elements in an unchecked position | accepts | `ARRAY_LONG` (M-10) | silent | C stricter |

No row is a disagreement between the plan and Python (Python is silent where the C parser is stricter), so no
proposal to change `manifest_check.py` is made (Task 3b rule). `manifest_check.py` is not edited.

## 10. Systematic mutation set (Task 3d; inputs of the differential check, Task 4)

A fixed, PRNG-free sweep over each of the 9 templates in `config/manifests/` (in `sorted()` file-name order). For a
template of `n` bytes `T[0 … n−1]`:

1. **deletions**: for each offset `i = 0 … n−1`, `T` without byte `i` (`n` inputs);
2. **bit flips**: for each offset `i = 0 … n−1`, `T` with bit 0 of byte `i` inverted (`n` inputs);
3. **truncations**: for each offset `i = 0 … n−1`, the prefix `T[0 … i−1]` of length `i` (`n` inputs; length 0 is the
   empty input; the full template itself is not a mutation);
4. **structural** (9 inputs, in this order):
   - S1 duplicate key: insert `"update_id": "dup", ` right after the first `{`;
   - S2 unknown key: insert `"zz_unknown": 1, ` right after the first `{`;
   - S3 nesting beyond the limit: replace the first `"run_as_user": 10` with `"run_as_user": {"a": {"b": 10}}` (depth 5);
   - S4 number out of range: replace the first `"priority_cap": 60` with `"priority_cap": 4294967296`;
   - S5 string over the length limit: replace the value of `image_ref` with 128 `a` characters;
   - S6 NUL byte: insert one `0x00` byte right after the first `{`;
   - S7 invalid UTF-8: replace the first character of the `service` value with the byte `0xFF`;
   - S8 trailing garbage: append `x` after the last byte;
   - S9 empty input: zero bytes.

Inputs are kept even when two operations produce the same bytes (deleting either of two equal neighbours), so the count
is exactly `3n + 9` per template. Counts, from `stat -c %s config/manifests/*.json` (run on 2026-12-05):

| Template | bytes n | deletions n | bit flips n | truncations n | structural 9 | total 3n+9 |
|---|---|---|---|---|---|---|
| `telematics-1.5.0.json` | 1047 | 1047 | 1047 | 1047 | 9 | 3150 |
| `telematics-1.5.0-rc2.comfort.json` | 1070 | 1070 | 1070 | 1070 | 9 | 3219 |
| `telematics-1.5.0-rc2.steering.json` | 1071 | 1071 | 1071 | 1071 | 9 | 3222 |
| `telematics-1.5.0-rc3.comfort.json` | 1070 | 1070 | 1070 | 1070 | 9 | 3219 |
| `telematics-1.5.0-rc3.steering.json` | 1071 | 1071 | 1071 | 1071 | 9 | 3222 |
| `telematics-1.5.0-rc4.json` | 1062 | 1062 | 1062 | 1062 | 9 | 3195 |
| `telematics-1.5.0-rc5.json` | 1062 | 1062 | 1062 | 1062 | 9 | 3195 |
| `telematics-1.5.0-tampered.json` | 1056 | 1056 | 1056 | 1056 | 9 | 3177 |
| `telematics-2.0.0.parked.json` | 1032 | 1032 | 1032 | 1032 | 9 | 3105 |
| **all 9** | | | | | | **28704** |

The differential script asserts these counts (from the file sizes it reads, and against this table) before it compares
anything. A template change changes the table; the table is regenerated by the same command and committed with it.

**Comparison.** Each input goes to `mf_parse` (via a small C driver) and to `manifest_check.check_template` in **one**
Python process (`json.loads` of the bytes decoded as UTF-8; a decode or JSON error is a reject of class ENCODING or
SYNTAX). The result is accept/reject per side; when both reject, C's class (§8) is compared with the classes of
Python's messages (unknown or missing field → KEY; `cpu_affinity` → CPU; `priority_cap` → CAP; `security_context` →
RUN_AS; `vehicle_mode` → MODE; `package` → PACKAGE; release or migration → MIGRATION; "not an object" or "must be a
list" → TYPE). Python reports every violation and C only the first in byte order, so a class difference is
informational; only an accept/reject disagreement needs a decision, and each one must fall into a §9 row.
