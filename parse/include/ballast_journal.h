/* parse/include/ballast_journal.h: journal codec, reader, durability gate and recovery input (B2 Task 5).
 * Specification: docs/JOURNAL_FORMAT.md, rules J-1 … J-29 (cited as "J-n" below).
 * Pure C11 like the core (J-19): no allocation, I/O, clock, global or static mutable state or floating point; the
 * caller owns every buffer. Checked by scripts/check-core-purity.sh --module parse. */
#ifndef BALLAST_JOURNAL_H
#define BALLAST_JOURNAL_H

#include <stddef.h>
#include <stdint.h>

#include "ballast_core.h"

#define J_FIXED 44u       /* §3 fixed part */
#define J_REC_MIN 64u     /* J-4 */
#define J_REC_MAX 168u    /* J-4: DECISION promote with 4 functions */
#define J_HDR_LEN 64u     /* §4 */
#define J_BOOT_ID_LEN 16u
#define J_FMT 1u
#define J_KIND_HEADER 1u
#define J_KIND_ENTRY 2u
#define J_TS_MAX CORE_NOW_MAX_US /* J-5: 2^62 */
#define J_OPEN_MAX 16u    /* recovery input: open forward actions reported (more sets open_overflow) */

/* error codes; the comment names the rule */
enum j_err {
    J_OK = 0,
    J_E_MAGIC,      /* J-3 */
    J_E_FMT,        /* J-3 */
    J_E_KIND,       /* J-3 */
    J_E_LEN,        /* J-4 */
    J_E_TS,         /* J-5 */
    J_E_HEADER,     /* J-6, J-8: a header field (seq, prev_crc, txid, policy_mode, nfn) */
    J_E_NO_HEADER,  /* J-6: the first record is an entry */
    J_E_DUP_HEADER, /* J-7 */
    J_E_NSLOTS,     /* J-9 */
    J_E_ENUM,       /* J-10 */
    J_E_NAME,       /* J-11 */
    J_E_CRC,        /* J-12 */
    J_E_CHAIN,      /* J-13 */
    J_E_SEQ,        /* J-15 */
    J_E_TXID,       /* J-16 */
    J_E_REC,        /* J-17 */
    J_E_TIME,       /* J-18 */
    J_E_TORN,       /* J-21: the buffer ends inside a record */
    J_E_ARG,        /* NULL argument */
    J_E_CAP,        /* output buffer too small */
    J_E_STATE,      /* durability gate: the journal is broken (J-26) */
    J_E_COUNT
};

/* reader stop status (J-21); J_ST_WALKING until j_reader_next has returned 0 */
enum j_status {
    J_ST_WALKING = 0, J_ST_CLEAN, J_ST_EMPTY, J_ST_TORN, J_ST_CORRUPT, J_ST_NO_HEADER, J_ST_DUP_HEADER, J_ST_COUNT
};

typedef struct {
    uint32_t policy_mode; /* J-8: CORE_POLICY_FULL or CORE_POLICY_READINESS_ONLY */
    uint32_t nfn;         /* 0 … CORE_FN_MAX */
    uint64_t config_digest; /* J-14 */
} j_header_t;

/* one decoded record (J-23) */
typedef struct {
    uint32_t kind; /* J_KIND_HEADER or J_KIND_ENTRY */
    uint32_t seq, prev_crc, crc, txid;
    uint8_t boot_id[J_BOOT_ID_LEN];
    int64_t ts_us;
    size_t off, len;  /* position in the buffer */
    j_header_t hdr;   /* kind = header */
    uint32_t state;   /* kind = entry: the core state after the step (SPEC §3.1) */
    core_jrec_t j;    /* kind = entry; members the record does not carry are 0, fn = CORE_NONE */
} j_record_t;

/* ---- primitives ---- */
uint32_t j_crc32c(const uint8_t *p, size_t n);                    /* J-12 */
uint64_t j_fnv1a64(uint64_t h, const uint8_t *p, size_t n);       /* J-14; start with J_FNV_BASIS */
#define J_FNV_BASIS UINT64_C(0xcbf29ce484222325)
/* J-14: digest of the configuration; returns 0 on NULL or nfn > CORE_FN_MAX */
uint64_t j_config_digest(const core_config_t *cfg, const core_profile_t *prof, uint32_t nfn);
/* J-9: slot count of (type, name) given the header's nfn; 0 when (type, name) is outside SPEC §3.1 */
uint32_t j_nslots(uint32_t type, uint32_t name, uint32_t nfn);

/* ---- encoder (J-25): one record, nothing written on refusal (*len = 0) ---- */
int j_encode_header(const j_header_t *h, const uint8_t boot_id[J_BOOT_ID_LEN], int64_t ts_us, uint8_t *out,
                    size_t cap, size_t *len, uint32_t *crc);
int j_encode_entry(const core_jrec_t *j, uint32_t state, uint32_t nfn, uint32_t seq, uint32_t prev_crc,
                   const uint8_t boot_id[J_BOOT_ID_LEN], int64_t ts_us, uint8_t *out, size_t cap, size_t *len,
                   uint32_t *crc);

/* ---- writer: the encoder plus the relational rules J-13, J-15 … J-18, so an append sequence that it accepts is
 * always read back CLEAN; on refusal nothing is written and the writer is unchanged ---- */
typedef struct {
    uint32_t started, nfn, next_seq, prev_crc, last_txid, last_rec, nrec;
    uint8_t last_boot[J_BOOT_ID_LEN];
    int64_t last_ts;
} j_writer_t;

void j_writer_init(j_writer_t *w);
int j_writer_header(j_writer_t *w, const j_header_t *h, const uint8_t boot_id[J_BOOT_ID_LEN], int64_t ts_us,
                    uint8_t *out, size_t cap, size_t *len);
int j_writer_entry(j_writer_t *w, const core_jrec_t *j, uint32_t state, const uint8_t boot_id[J_BOOT_ID_LEN],
                   int64_t ts_us, uint8_t *out, size_t cap, size_t *len);

/* ---- reader (J-19 … J-23): an iterator over a caller-provided buffer ---- */
typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t off;          /* start of the next record = length of the trusted prefix so far (valid_len) */
    uint32_t nrec;       /* trusted records returned, the header included */
    uint32_t status;     /* enum j_status */
    uint32_t err;        /* enum j_err: why the walk stopped (J_OK when CLEAN or EMPTY) */
    size_t tail_off, tail_len; /* the discarded tail (J-20); tail_off = valid_len */
    uint32_t have_hdr;
    j_header_t hdr;
    uint32_t last_kind, last_seq, last_crc, last_txid, last_rec;
    uint8_t last_boot[J_BOOT_ID_LEN];
    int64_t last_ts;
    uint64_t work;       /* bytes examined (fixed-part fields and CRC input): the J-19 bound is checked on it */
} j_reader_t;

void j_reader_init(j_reader_t *r, const uint8_t *buf, size_t len);
/* 1: a trusted record was stored in *out; 0: the walk has ended (r->status, r->err, r->tail_* are final) */
int j_reader_next(j_reader_t *r, j_record_t *out);
/* J-24: continue appending after a finished walk: the writer continues from the last trusted record; the caller
 * truncates the file to r->off first. Returns J_E_ARG if the walk has not ended or no header was trusted. */
int j_writer_resume(j_writer_t *w, const j_reader_t *r);

/* ---- durability gate (J-26, J-27): when the shell may deliver JD / JF to the core. Records are the core's rec
 * (J-27), strictly increasing. JD rec only after a successful fsync, for the highest record written before it
 * (prefix semantics). A failed write or fsync delivers exactly one JF, for the lowest record not yet durable (SPEC
 * §12.5 accepts one JF; a second would be a duplicate_event); after it the gate is broken and delivers nothing
 * more (fail closed: no JD ever again). ---- */
enum { J_DELIVER_NONE = 0, J_DELIVER_JD, J_DELIVER_JF };
typedef struct {
    uint32_t broken;      /* a write or fsync failed */
    uint32_t pending;     /* records written since the last successful fsync */
    uint32_t pending_lo, pending_hi; /* lowest and highest of them */
    uint32_t last_rec;    /* highest rec passed to j_sync_write */
    uint32_t durable_rec; /* highest rec delivered as JD */
} j_sync_t;

void j_sync_init(j_sync_t *s);
/* after write() of the record with core rec `rec`: ok = 1 for a complete write. Sets *deliver and *rec_out.
 * J_E_REC: rec is 0 or not above the last one (nothing changes); J_E_STATE: the gate is already broken. */
int j_sync_write(j_sync_t *s, uint32_t rec, int ok, uint32_t *deliver, uint32_t *rec_out);
/* after fsync() returned: ok = 1 for success. J_E_STATE: the gate is already broken (delivers nothing). */
int j_sync_fsync(j_sync_t *s, int ok, uint32_t *deliver, uint32_t *rec_out);

/* ---- recovery input (J-28): facts about the last transaction of the trusted prefix; decides nothing ---- */
typedef struct {
    uint32_t kind, aid;
} j_open_t;

typedef struct {
    uint32_t status, err; /* the reader's stop (J-21) */
    size_t valid_len, tail_off, tail_len;
    uint32_t nrec;
    uint32_t has_header;
    j_header_t hdr;
    uint32_t has_tx;      /* at least one entry in the trusted prefix */
    uint32_t txid, last_state, last_rec;
    uint32_t intent_mask; /* bit k: a forward INTENT of kind k (0 … 4) exists, with or without DONE */
    uint32_t n_open, open_overflow;
    j_open_t open[J_OPEN_MAX]; /* forward INTENTs without a DONE, in journal order */
    uint32_t max_aid;     /* highest aid in an INTENT or DONE of the transaction (0 = none) */
    uint32_t route_switch_ok; /* DONE route_switch with result ok */
    uint32_t has_rollback, rollback_reason;
    /* C-16 (Q-57 (b), SPEC §12.8 RV-1): the last DONE of each rollback kind after the last DECISION rollback */
    core_rb_done_t rb_route_restore, rb_stop_graceful, rb_stop_forced;
    uint32_t has_terminal, terminal_name; /* DECISION reject, commit or terminal (CORE_D_*) */
    uint32_t has_last;    /* a trusted record exists (the header counts) */
    uint8_t last_boot[J_BOOT_ID_LEN];
    int64_t last_ts;
    uint32_t cross_boot;  /* has_last and last_boot differs from the current boot (plan §7.3 step 5) */
} j_recovery_t;

int j_recovery_input(const uint8_t *buf, size_t len, const uint8_t cur_boot[J_BOOT_ID_LEN], j_recovery_t *out);

/* ---- J-29: the SPEC_QUESTIONS Q-39 default. SIMULATOR ONLY: not a recovery specification (SPEC D7); replaced by
 * the step C/D recovery. Terminal record or no transaction: no action. Otherwise a route_switch INTENT gives a
 * route restore to PREV and a start INTENT a candidate stop (graceful, then forced); new actions take aids from
 * next_aid = max_aid + 1 upward in R4 order (restore, then stop). ---- */
typedef struct {
    uint32_t act;      /* 0 = no action */
    uint32_t restore;  /* route restore to PREV */
    uint32_t stop;     /* stop the candidate */
    uint32_t next_aid;
} j_q39_t;

int j_q39_default(const j_recovery_t *in, j_q39_t *out);

const char *j_err_name(int err);
const char *j_status_name(int status);

#endif
