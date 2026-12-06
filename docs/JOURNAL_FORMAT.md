# Ballast journal format (B2)

Status: specification for the journal codec and reader in `parse/` (B2 Task 5). Source of the fields: plan §7.1
(`seq, txid, type, state, action, params, measured values, boot_id, ts_monotonic_us, prev_crc, crc`). The plan
marks the record format `[ASSUMPTION]`; every layout choice below is therefore `[ASSUMPTION]` unless it cites the
plan or `docs/SPEC.md`. Every rule has an ID `J-n`; `docs/TRACE.md` maps each rule to its positive and negative
test. Evidence class of everything built on this document in B2: E-H (host only). Durability on `/data`
(plan §7.5 FM-1 … FM-4) is step D and is not claimed here.

## 1. Scope and split of responsibilities

| Concern | Owner |
|---|---|
| deciding which records exist and in which order (`J` actions, SPEC §5.1, §5.2) | the core (`core_step`) |
| bytes of a record, CRC chain, file header, reading a byte buffer back, torn-tail discard | this format: the codec and reader in `parse/` (pure C11) |
| `write()`, `fsync()`, file handling, delivering `JD` / `JF` to the core, timeouts | the shell: the simulator (B2) and the step D adapter |
| what recovery does with the records it reads | not specified yet (SPEC D7: no `core_recover`); B2 provides only the recovery **input** (§8, Q-39) |

## 2. Encoding conventions

- **J-1** Every multi-byte integer is little-endian. Signed integers are two's complement. There is no padding and no
  alignment requirement: a reader decodes byte by byte, so the format does not depend on the host's endianness or
  structure layout.
- **J-2** A journal is a byte sequence of whole records, one after another, with nothing between them. The first record
  is the file header record (§4); every later record is an entry record (§5).

## 3. Common record layout

Every record, header or entry, starts with the same 44-byte fixed part and ends with a 4-byte CRC:

| Offset | Size | Field | Rule |
|---|---|---|---|
| 0 | 4 | `magic` | bytes `42 4C 53 4A` (`"BLSJ"`, as a little-endian u32 `0x4A534C42`) |
| 4 | 2 | `rec_len` | u16, total size of this record in bytes, CRC included |
| 6 | 1 | `fmt` | format version, `1` |
| 7 | 1 | `kind` | `1` = file header, `2` = entry |
| 8 | 4 | `seq` | u32, plan §7.1 `seq (monotonic)` |
| 12 | 4 | `prev_crc` | u32, the `crc` of the previous record; `0` in the file header |
| 16 | 16 | `boot_id` | plan §7.1: the 128-bit boot identifier, raw bytes |
| 32 | 8 | `ts_us` | i64, plan §7.1 `ts_monotonic_us`: `CLOCK_MONOTONIC` µs, comparable only within one `boot_id` |
| 40 | 4 | `txid` | u32, the transaction id; `0` in the file header |
| 44 | `rec_len − 48` | body | §4 (header) or §5 (entry) |
| `rec_len − 4` | 4 | `crc` | u32, CRC-32C of bytes `[0, rec_len − 4)` (§6) |

- **J-3** `magic` is exactly `42 4C 53 4A`, `fmt` is exactly `1`, `kind` is `1` or `2`. Anything else makes the record
  invalid.
- **J-4** Record size. `rec_len` is at least `J_REC_MIN = 64` and at most `J_REC_MAX = 168`, and it must equal the size
  that the record's kind and contents define (§4: 64; §5: `56 + 8 × nslots`). A length outside the bounds is rejected
  **before** any byte beyond the 44-byte fixed part is read as content. The reader never trusts `rec_len` to allocate
  or to skip: it only compares it with the defined size. `J_REC_MAX = 168` is the largest record the core can produce
  (a `DECISION promote` with 4 functions, §5); the size is `[ASSUMPTION]` and changes only with this document.
- **J-5** `ts_us` is in `0 … 2^62` (SPEC §2 time range). A negative or larger value makes the record invalid.

## 4. File header record (`kind = 1`)

Body (16 bytes), so `rec_len = 64`:

| Offset | Size | Field | Rule |
|---|---|---|---|
| 44 | 4 | `policy_mode` | u32, `0` = `full`, `1` = `readiness_only` (SPEC §3.4, D9) |
| 48 | 4 | `nfn` | u32, number of protected functions, `0 … 4` (SPEC §12.7 `FN_MAX`) |
| 52 | 8 | `config_digest` | u64, §7 |

- **J-6** The first record of a journal is a file header with `seq = 0`, `prev_crc = 0` and `txid = 0`. A journal whose
  first complete record is not a valid file header is **headerless**: the reader returns no records (status
  `NO_HEADER`), because without the header the policy and the function count are unknown, and nothing is trusted.
- **J-7** Exactly one file header per journal. A header record at any later position is invalid (status
  `DUP_HEADER` at that offset; it and everything after it are the discarded tail, §9). A change of `policy_mode`,
  `nfn` or the configuration therefore starts a **new** journal file `[ASSUMPTION]` (the step D adapter's rule for
  naming and rotating files is step D).
- **J-8** D9: the policy appears in the header record of every journal, so a journal is self-describing (Q-33: the
  journal header always names the policy, including `full`, unlike the trace INIT line).

## 5. Entry record (`kind = 2`)

Body: an 8-byte entry head, then `nslots` 8-byte slots, so `rec_len = 56 + 8 × nslots`:

| Offset | Size | Field | Rule |
|---|---|---|---|
| 44 | 4 | `rec` | u32, the core's record id (SPEC §5.1), `≥ 1` |
| 48 | 1 | `type` | plan §7.1 `type`: `0` INTENT, `1` DONE, `2` DECISION, `3` HOLD, `4` NOTE (SPEC §3.1 numbering) |
| 49 | 1 | `name` | the record name of SPEC §5.2 (for INTENT and DONE the action kind) |
| 50 | 1 | `state` | plan §7.1 `state`: the core state (SPEC §3.1 numbering, `0 … 12`) **after** the step that emitted the record |
| 51 | 1 | `nslots` | number of slots, fixed by `(type, name)` (table below) |
| 52 | `8 × nslots` | slots | i64 each, in the order of the table: plan §7.1 `action`, `params` and `measured values` |

Slot table (field names are the `core_jrec_t` members; the order is the SPEC §5.2 trace order):

| type / name | nslots | slots, in order |
|---|---|---|
| INTENT (name = kind `0 … 4`) | 2 | `kind, aid` |
| DONE (name = kind `0 … 8`) | 4 | `kind, aid, result, cause` |
| DECISION `update_request` | 3 | `u1 (update), u2 (from), u3 (to)` |
| DECISION `check_passed` | 2 | `u1 (mode), u2 (seq)` |
| DECISION `reject` | 3 | `reason, ignored, suppressed` |
| DECISION `promote` | `2 + 3 × nfn` | `dur_us (hold_us), nfn`, then for each function `i = 0 … nfn−1`: `win[i][0] (late), win[i][1] (warnings), win[i][2] (samples)` |
| DECISION `rollback` | 10 | `reason, what_cls, what, fn, m1, m2, m3, contain, route, stop` |
| DECISION `commit` | 4 | `dur_us (pass_us), offcpu, ignored, suppressed` |
| DECISION `terminal` | 9 | `outcome, contain, route, stop, route_short, stop_short, left, ignored, suppressed` |
| HOLD (name `0 … 3`) | 4 | `what_cls, what, fn, reason` |
| NOTE (name `0 … 27`) | 1 | `ref` |

The maximum is `DECISION promote` with `nfn = 4`: 14 slots, `rec_len = 56 + 112 = 168 = J_REC_MAX`. The minimum entry is
a NOTE: `rec_len = 64`.

- **J-9** `nslots` must equal the table value for `(type, name)`; for `DECISION promote` the slot `nfn` must equal the
  header's `nfn`. A mismatch makes the record invalid.
- **J-10** Every enumerated value is inside its SPEC §3.1 enumeration: `type`, `name` (per type), `state`, `kind`
  (`0 … 4` for INTENT, `0 … 8` for DONE), `result` (`0 … 3`), `cause` (`0 … 4`), `reason` (`0 … CORE_R_COUNT−1`),
  `what_cls` (`0 … 2`), `what` (signal `0 … 5` when `what_cls` is a signal, kind `0 … 8` when it is a kind, `0` when
  none), `fn` (`< nfn` or `0xFFFFFFFF` = none), `contain` (`0 … 5`), `route` (`0 … 4`), `stop` (`0 … 6`), `outcome`
  (`ROLLED_BACK` or `ATTENTION`), `route_short` and `stop_short` (`0 … 4`), `left` (`0 … 3`). A slot that holds a
  u32 field is in `0 … 2^32−1`; a counter slot (`ignored`, `suppressed`) is in `0 … 2^63−1`; `dur_us`, `m1 … m3` are
  any i64. A value outside its range makes the record invalid. A record the reader returns can therefore always be
  rendered by the SPEC §14 trace printer.
- **J-11** The `name` byte of INTENT and DONE equals their `kind` slot.

## 6. CRC and the chain

- **J-12** CRC variant: **CRC-32C** (Castagnoli; reflected polynomial `0x82F63B78`, initial value `0xFFFFFFFF`, final
  XOR `0xFFFFFFFF`, input and output reflected). Check value: CRC-32C of the ASCII bytes `123456789` is `0xE3069283`.
  `[ASSUMPTION]`, reason: for the short records of this format (64 … 168 bytes) CRC-32C has a larger minimum
  Hamming distance than CRC-32/IEEE at the same cost, and it is the CRC that storage formats with torn-write
  detection use (iSCSI, ext4 and btrfs metadata). A bitwise implementation needs no table and no static state, so the
  codec stays pure. It detects accidental corruption only; it is **not** an integrity protection against an attacker
  (the package digest, plan §3.4, is a separate SHA-256 check by the adapter).
- **J-13** `crc` covers every byte of the record before it, **including** `prev_crc`. Chain: the file header has
  `prev_crc = 0`; every later record's `prev_crc` equals the `crc` of the record immediately before it. A record whose
  own CRC is wrong, or whose `prev_crc` does not equal the previous record's `crc`, is invalid (plan §7.1
  "CRC-chained").

## 7. Configuration digest

- **J-14** `config_digest` = FNV-1a 64 (offset basis `0xcbf29ce484222325`, prime `0x100000001b3`) over this byte
  sequence: every `core_config_t` field in declaration order as a u32 little-endian (SPEC §3.4, 16 fields from
  `journal_timeout_ms` to `policy_mode`), then `nfn` as a u32, then for each profile `0 … nfn−1` every
  `core_profile_t` field in declaration order as a u32 (13 fields from `cpu` to `allowed_cpu_mask`).
  `[ASSUMPTION]`, reason: the digest identifies which configuration produced a journal or a simulator trace, so that
  two runs are compared only under the same configuration; FNV-1a 64 is short, pure and has published check values
  (`""` → `0xcbf29ce484222325`, `"a"` → `0xaf63dc4c8601ec8c`). It is not a security digest. The same function is used
  for the simulator trace header (`docs/SIM_SPEC.md`).

## 8. Sequence and transaction rules

- **J-15** `seq`: the file header has `seq = 0`; every later record has `seq` = the previous record's `seq + 1` (plan
  §7.1 "monotonic", made strict so a missing record is detected). A gap, a repeat or a decrease makes that record
  invalid.
- **J-16** `txid`: every entry has `txid ≥ 1`; along the journal, `txid` never decreases. Records of one transaction
  are contiguous: when `txid` increases, the earlier transaction has ended in this file `[ASSUMPTION]` (a new update
  starts a new core instance with a new `txid`, SPEC §4 INIT).
- **J-17** `rec`: within one `txid`, the first entry has the `rec` the core gave it and each next entry has
  `rec` = previous `rec + 1` (the core assigns record ids strictly increasing in output order, SPEC §5.1, and the shell
  journals every `J` action in output order, so the journal of one transaction has no gaps). A gap, a repeat or a
  decrease within one `txid` makes the record invalid. The first entry of a new `txid` may have any `rec ≥ 1`.
- **J-18** Time: `ts_us` never decreases between two consecutive records with the same `boot_id` (one monotonic clock).
  Across different `boot_id` values no order is implied (plan §7.1). A decrease within one boot makes the record
  invalid.

## 9. The reader and the torn-tail rule (BI-9)

The reader is a pure function over a caller-provided byte buffer.

- **J-19** Contract: no allocation, no I/O, no global or static mutable state, no floating point; it reads only
  `buf[0 … len−1]`; work is bounded by `O(len)`: it visits each record once, each record costs at most
  `J_REC_MAX` CRC steps, and it advances by at least `J_REC_MIN` bytes per returned record. It is the same
  purity contract as the core (SPEC §1) and is checked by `scripts/check-core-purity.sh`.
- **J-20** Prefix rule: the reader walks from offset 0 and validates each record against J-3 … J-18: every field of
  the fixed part and of the entry head is checked as soon as all of its bytes are present, in byte order (magic,
  `rec_len` bounds, `fmt`, `kind` and its position, `seq`, `prev_crc`, `ts_us` and its order, `txid`, then `rec`,
  `type`, `name`, `state`, `nslots` and the exact `rec_len`); the slot values (J-9 … J-11) and the record's own CRC
  (J-12) are checked once the record is complete, the CRC last. The error code is therefore the first failing
  field in byte order. It
  returns the records before the **first** invalid or incomplete record and **never reads past it**: that record
  and everything after it is the **tail**, which is discarded and never trusted, even if later bytes would form
  CRC-valid records (BI-9: "invalid tail discarded, not trusted"; plan §7.1, §7.5 FM-2). The reader reports the
  length of the trusted prefix (`valid_len`), the number of trusted records, the tail's offset and length, and why
  the walk stopped.
- **J-21** Stop status, one of: `CLEAN` (the buffer ends exactly at a record boundary), `EMPTY` (`len = 0`: no journal
  yet), `TORN` (the buffer ends inside a record: fewer bytes remain than the 44-byte fixed part, or fewer than its
  declared `rec_len`, and every byte that is present is consistent so far: each magic byte present matches, and
  every fixed-part and entry-head field whose bytes are all present passes its rule; slot values and the CRC cannot
  be checked before the record is complete), `CORRUPT` (a complete record, or a fixed
  part, fails J-3 … J-18; the error code names the rule and the offset is the record's start), `NO_HEADER` (J-6),
  `DUP_HEADER` (J-7). `TORN` is the expected result of a write interrupted by a crash; `CORRUPT` is reported
  separately because it is not explained by an interrupted append.
- **J-22** The reader never returns a record whose CRC fails or whose chain link is broken, and never returns a record
  after the first bad one (checked by the bit-flip and truncation sweeps of Task 5 and by the fuzz oracles of Task 6).
- **J-23** Decoded records are returned in journal order, one at a time, into a caller-provided structure (an iterator:
  `init`, then `next` until it reports the end); the header fields are available after the first call.

## 10. Writing and "durable" at the core boundary

- **J-24** Append-only: the shell only appends whole records at the end and never modifies or rewrites a record (plan
  §7.1, BI-9). After a crash the trusted prefix (J-20) is kept and the next record is appended **at the end of the
  trusted prefix**: the discarded tail is overwritten by the next append (in a file: truncate to `valid_len`, then
  append) `[ASSUMPTION]`; the discard is reported (plan §7.1 "discarded on recovery and noted"; the NOTE itself is a
  recovery record, step C/D).
- **J-25** The encoder takes one core `J` action (`core_jrec_t`), the core state after the step, the `seq`, the
  `prev_crc`, the `boot_id` and `ts_us`, and produces exactly one record; it refuses (and writes nothing) if any value
  is outside J-10, so it can never produce a record that the reader would reject.
- **J-26** "Durable" at the core boundary (SPEC §4 `JD`, §12.5, §12.6, BI-6): the core only **emits** the `J` action
  and never assumes durability. The shell appends the record and calls `fsync()`; only after that call has
  **returned successfully in this process** does it deliver `JD rec` (prefix semantics: the record and every lower
  record id of the transaction are durable). A failed or short `write()`, or a failed `fsync()`, is delivered as `JF
  rec`; a missing `JD` is resolved by the core's own `journal_timeout_ms` (SPEC §12.2). Because the core accepts one
  `JF` only (SPEC §12.5: a second is a `duplicate_event`), the shell delivers exactly one `JF`, for the lowest record
  not yet durable, and after it delivers neither `JD` nor `JF` again (fail closed); the pure gate `j_sync_*` in
  `parse/` implements this rule `[ASSUMPTION]`. A record found readable in a
  file after a restart is **not** durable until the recovering process has `fsync()`ed it (plan §7.4 journal-tail
  states). In the simulator `fsync()` is a modelled latency with injected failures (`docs/SIM_SPEC.md`).
- **J-27** The record id `rec` in `JD` / `JF` is the core's `rec` (SPEC §5.1), not the journal `seq`.

## 11. Recovery input (what B2 provides; plan §7.3, §7.4)

B2 provides a pure **recovery-input builder** over the reader's output; it decides nothing. Since C-11 (Q-39 / DR-C1
option (a), 2026-12-06) the recovery decision is the core entry `core_recover` (SPEC §12.8 RV-1 … RV-9), whose input
`core_recovery_in_t` is filled from J-28; reading the journal and reconciliation with the actual state stay step D.

- **J-28** For the last transaction in the trusted prefix it reports: `txid`, the last `state`, the highest `rec`, the
  forward actions with an `INTENT` and no `DONE` (kind, aid), the set of forward kinds with an `INTENT` (with or
  without `DONE`) and the highest `aid` in an `INTENT` or `DONE` (both needed by the Q-39 default, `docs/SIM_SPEC.md`
  S-21), whether `DONE route_switch` with result ok exists,
  whether a `DECISION rollback` exists (with the reason of the last one), **(C-16, Q-57 (b))** for each of `route_restore`,
  `stop_graceful` and `stop_forced` whether a `DONE` of that kind follows the last `DECISION rollback` and the `result` and
  `cause` of the last such `DONE` (SPEC §12.8 RV-1, RV-10), whether a terminal record exists (`DECISION reject`,
  `commit` or `terminal`), the `boot_id` and `ts_us` of the last record, whether that `boot_id` differs from the
  current one (plan §7.3 step 5 cross-boot), the header's policy and digest, and the reader's stop status and tail.
- **J-29** The mapping from this input to a recovery action is not specified (SPEC D7). The default that B2 uses in
  the simulator, and only there, is `SPEC_QUESTIONS.md` Q-39 (the safest default, fail closed toward last-known-good);
  it is labelled as that default wherever it appears and is replaced by the step C/D recovery specification. It is
  the pure function `j_q39_default` in `parse/` (named and documented "simulator only"): no transaction or a terminal
  record → no action; otherwise a `route_switch` INTENT → route restore to PREV and a `start` INTENT → stop the
  candidate, the new actions numbered from the highest `aid` + 1 in R4 order (restore, then stop).

## 12. Rule index

| Rule | Topic |
|---|---|
| J-1, J-2 | byte order, records back to back |
| J-3 … J-5 | fixed part: magic, version, kind, length bounds, time range |
| J-6 … J-8 | file header: first, unique, carries policy, nfn and config digest |
| J-9 … J-11 | entry: slot count, enumeration ranges, name = kind |
| J-12, J-13 | CRC-32C and the chain |
| J-14 | configuration digest |
| J-15 … J-18 | seq, txid, rec, time order |
| J-19 … J-23 | the reader: purity, prefix rule, stop status, never past the first bad record, iterator |
| J-24 … J-27 | writing, append-only, durability at the core boundary |
| J-28, J-29 | recovery input; mapping deferred (Q-39) |
