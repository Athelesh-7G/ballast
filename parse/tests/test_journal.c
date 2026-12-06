/* parse/tests/test_journal.c: one positive and one negative test per rule J-1 … J-29 of docs/JOURNAL_FORMAT.md, plus
 * the sweeps of Prompt 19 Task 5 (round trip of every slot layout and of real core output, chain break at every
 * position, truncation at every byte offset, bit flip at every bit). Known-answer values: CRC-32C and FNV-1a 64 check
 * values from the format document; configuration digests from tests/scripts/journal_digest_kat.py (an independent
 * Python implementation reading core/include/ballast_core.h and core/tests/th.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ballast_journal.h"
#include "th.h"

static const uint8_t BA[16] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                               0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10};
static const uint8_t BB[16] = {0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8,
                               0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xC0};

/* a precondition of the rest of a test: fail the test and return (no arithmetic on a journal that was not built) */
#define NEED(c)                                                                                                        \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            th_ck(0, __FILE__, __LINE__, "NEED " #c);                                                                  \
            return;                                                                                                    \
        }                                                                                                              \
    } while (0)

/* ---- little-endian helpers (J-1) ---- */
static uint16_t g16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t g32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void p16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void p32(uint8_t *p, uint32_t v)
{
    int i;
    for (i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}
static void p64(uint8_t *p, uint64_t v)
{
    int i;
    for (i = 0; i < 8; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}
/* recompute the CRC of the record at p from its own rec_len (only for rec_len within J-4 bounds) */
static void recrc(uint8_t *p)
{
    size_t n = g16(p + 4);
    if (n >= J_REC_MIN && n <= J_REC_MAX)
        p32(p + n - 4, j_crc32c(p, n - 4));
}

/* ---- records ---- */
static core_jrec_t jr(uint32_t type, uint32_t name)
{
    core_jrec_t j;
    memset(&j, 0, sizeof j);
    j.type = type;
    j.name = name;
    j.fn = CORE_NONE;
    if (type == CORE_J_INTENT || type == CORE_J_DONE)
        j.kind = name;
    return j;
}
static core_jrec_t j_intent(uint32_t kind, uint32_t aid)
{
    core_jrec_t j = jr(CORE_J_INTENT, kind);
    j.aid = aid;
    return j;
}
static core_jrec_t j_done(uint32_t kind, uint32_t aid, uint32_t result, uint32_t cause)
{
    core_jrec_t j = jr(CORE_J_DONE, kind);
    j.aid = aid;
    j.result = result;
    j.cause = cause;
    return j;
}
static core_jrec_t j_note(uint32_t name, uint32_t ref)
{
    core_jrec_t j = jr(CORE_J_NOTE, name);
    j.ref = ref;
    return j;
}

static int jrec_eq(const core_jrec_t *a, const core_jrec_t *b)
{
    int i, k;
    if (a->rec != b->rec || a->txid != b->txid || a->type != b->type || a->name != b->name || a->kind != b->kind ||
        a->aid != b->aid || a->result != b->result || a->cause != b->cause || a->u1 != b->u1 || a->u2 != b->u2 ||
        a->u3 != b->u3 || a->reason != b->reason || a->what_cls != b->what_cls || a->what != b->what ||
        a->fn != b->fn || a->m1 != b->m1 || a->m2 != b->m2 || a->m3 != b->m3 || a->contain != b->contain ||
        a->route != b->route || a->stop != b->stop || a->outcome != b->outcome || a->route_short != b->route_short ||
        a->stop_short != b->stop_short || a->left != b->left || a->ignored != b->ignored ||
        a->suppressed != b->suppressed || a->dur_us != b->dur_us || a->offcpu != b->offcpu || a->nfn != b->nfn ||
        a->ref != b->ref)
        return 0;
    for (i = 0; i < (int)CORE_FN_MAX; i++)
        for (k = 0; k < 3; k++)
            if (a->win[i][k] != b->win[i][k])
                return 0;
    return 1;
}

/* ---- a journal under construction (writer) ---- */
#define NMAX 64
typedef struct {
    uint8_t b[8192];
    size_t len;
    size_t off[NMAX + 1];
    uint32_t n, next_rec, txid;
    core_jrec_t j[NMAX];
    uint32_t st[NMAX];
    j_writer_t w;
    int ok;
} jb_t;
static jb_t SJ, XJ; /* the sample journal and a scratch journal */

static void jb_hdr(jb_t *x, uint32_t policy, uint32_t nfn, const uint8_t *boot, int64_t ts)
{
    j_header_t h;
    size_t n = 0;
    memset(x, 0, sizeof *x);
    h.policy_mode = policy;
    h.nfn = nfn;
    h.config_digest = UINT64_C(0x1122334455667788);
    j_writer_init(&x->w);
    x->ok = j_writer_header(&x->w, &h, boot, ts, x->b, sizeof x->b, &n) == J_OK && n == J_HDR_LEN;
    x->len = n;
    x->n = 1;
    x->off[1] = n;
    x->next_rec = 1;
    x->txid = 7;
}
/* append: rec and txid are assigned (next_rec, x->txid) unless j.rec / j.txid are set */
static void jb_add(jb_t *x, core_jrec_t j, uint32_t state, const uint8_t *boot, int64_t ts)
{
    size_t n = 0;
    if (!j.txid)
        j.txid = x->txid;
    if (!j.rec)
        j.rec = x->next_rec;
    if (x->n >= NMAX) {
        x->ok = 0;
        return;
    }
    if (j_writer_entry(&x->w, &j, state, boot, ts, x->b + x->len, sizeof x->b - x->len, &n) != J_OK ||
        n < J_REC_MIN) {
        x->ok = 0;
        return;
    }
    x->next_rec = j.rec + 1;
    x->j[x->n] = j;
    x->st[x->n] = state;
    x->len += n;
    x->n++;
    x->off[x->n] = x->len;
}

/* the sample: header (full, nfn 1) and 12 entries of transaction 7 covering most slot layouts; ts = 1000·(k+1) */
static int sample(void)
{
    core_jrec_t j;
    jb_hdr(&SJ, CORE_POLICY_FULL, 1, BA, 1000);
    j = jr(CORE_J_DECISION, CORE_D_UPDATE_REQUEST);
    j.u1 = 1;
    j.u2 = 140;
    j.u3 = 150;
    jb_add(&SJ, j, CORE_CHECK, BA, 2000);
    j = jr(CORE_J_DECISION, CORE_D_CHECK_PASSED);
    j.u1 = CORE_MODE_PARKED;
    j.u2 = 3;
    jb_add(&SJ, j, CORE_IMPORT, BA, 3000);
    jb_add(&SJ, j_intent(CORE_K_IMPORT, 1), CORE_IMPORT, BA, 4000);
    jb_add(&SJ, j_done(CORE_K_IMPORT, 1, CORE_RES_OK, CORE_CAUSE_NONE), CORE_STAGE, BA, 5000);
    j = jr(CORE_J_HOLD, CORE_H_UNKNOWN);
    j.what_cls = CORE_WHAT_SIG;
    j.what = CORE_SIG_FN;
    j.fn = 0;
    j.reason = CORE_R_AWAITING_FIRST_SAMPLE;
    jb_add(&SJ, j, CORE_VALIDATE, BA, 6000);
    j = jr(CORE_J_DECISION, CORE_D_PROMOTE);
    j.dur_us = 10000000;
    j.nfn = 1;
    j.win[0][0] = 0;
    j.win[0][1] = 1;
    j.win[0][2] = 200;
    jb_add(&SJ, j, CORE_PROMOTE, BA, 7000);
    jb_add(&SJ, j_intent(CORE_K_ROUTE_SWITCH, 4), CORE_PROMOTE, BA, 8000);
    jb_add(&SJ, j_done(CORE_K_ROUTE_SWITCH, 4, CORE_RES_OK, CORE_CAUSE_NONE), CORE_WATCH, BA, 9000);
    j = jr(CORE_J_DECISION, CORE_D_ROLLBACK);
    j.reason = CORE_R_EVIDENCE_FAIL;
    j.what_cls = CORE_WHAT_SIG;
    j.what = CORE_SIG_FN;
    j.fn = 0;
    j.m1 = 3;
    j.m2 = 1;
    j.m3 = -5;
    j.contain = CORE_CT_PENDING;
    j.route = CORE_RT_PENDING;
    j.stop = CORE_SP_PENDING;
    jb_add(&SJ, j, CORE_ROLLBACK, BA, 10000);
    jb_add(&SJ, j_done(CORE_K_CONTAIN, 5, CORE_RES_OK, CORE_CAUSE_NONE), CORE_ROLLBACK, BA, 11000);
    j = jr(CORE_J_DECISION, CORE_D_TERMINAL);
    j.outcome = CORE_ROLLED_BACK;
    j.contain = CORE_CT_DONE;
    j.route = CORE_RT_RESTORED;
    j.stop = CORE_SP_DONE;
    j.left = CORE_LEFT_IMAGE | CORE_LEFT_CONTAINER;
    j.ignored = 2;
    jb_add(&SJ, j, CORE_ROLLED_BACK, BA, 12000);
    jb_add(&SJ, j_note(CORE_N_HOLD_CLEARED, 9), CORE_ROLLED_BACK, BA, 13000);
    return SJ.ok && SJ.n == 13;
}

/* ---- reader helpers ---- */
static j_reader_t R;
static j_record_t RR[NMAX];
static uint32_t walk(const uint8_t *b, size_t n)
{
    j_record_t x;
    uint32_t k = 0;
    j_reader_init(&R, b, n);
    while (k < NMAX && j_reader_next(&R, &x))
        RR[k++] = x;
    return k;
}
static uint8_t CP[8192];
static size_t cpy(const jb_t *x)
{
    memcpy(CP, x->b, x->len);
    return x->len;
}
/* expect: the walk of b[0, n) stops with status st and error er after exactly k trusted records */
static int stops(const uint8_t *b, size_t n, uint32_t k, uint32_t st, uint32_t er)
{
    uint32_t got = walk(b, n);
    if (got == k && R.status == st && R.err == er)
        return 1;
    printf("    walk: %u records (want %u), status %s (want %s), err %s (want %s), off %zu\n", got, k,
           j_status_name((int)R.status), j_status_name((int)st), j_err_name((int)R.err), j_err_name((int)er), R.off);
    return 0;
}

/* ================= J-1 byte order ================= */
static void J1_pos_little_endian_layout(void)
{
    uint8_t b[J_HDR_LEN];
    j_header_t h = {CORE_POLICY_READINESS_ONLY, 2, UINT64_C(0x1122334455667788)};
    size_t n = 0;
    uint32_t crc = 0;
    static const uint8_t want[60] = {
        0x42, 0x4C, 0x53, 0x4A, 0x40, 0x00, 0x01, 0x01, 0, 0, 0, 0, 0, 0, 0, 0,
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
        0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, 0, 0, 0, 0,
        0x01, 0, 0, 0, 0x02, 0, 0, 0, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11};
    CK(j_encode_header(&h, BA, INT64_C(0x0102030405060708), b, sizeof b, &n, &crc) == J_OK);
    CK(n == J_HDR_LEN && memcmp(b, want, sizeof want) == 0);
    CK(g32(b + 60) == crc && crc == j_crc32c(b, 60));
}
static void J1_neg_big_endian_fields_refused(void)
{
    uint8_t b[J_HDR_LEN];
    j_header_t h = {CORE_POLICY_FULL, 1, 1};
    size_t n = 0;
    uint32_t crc = 0;
    CK(j_encode_header(&h, BA, 0, b, sizeof b, &n, &crc) == J_OK);
    b[4] = 0x00; /* rec_len written big-endian: 00 40 reads as 0x4000 */
    b[5] = 0x40;
    CK(stops(b, sizeof b, 0, J_ST_NO_HEADER, J_E_LEN));
    NEED(sample());
    cpy(&SJ);
    p32(CP + SJ.off[1] + 8, 0x01000000u); /* seq 1 big-endian */
    recrc(CP + SJ.off[1]);
    CK(stops(CP, SJ.len, 1, J_ST_CORRUPT, J_E_SEQ));
}

/* ================= J-2 records back to back ================= */
static void J2_pos_records_back_to_back(void)
{
    uint32_t k;
    NEED(sample());
    CK(stops(SJ.b, SJ.len, SJ.n, J_ST_CLEAN, J_OK));
    for (k = 0; k < SJ.n; k++)
        CK(RR[k].off == SJ.off[k] && RR[k].len == SJ.off[k + 1] - SJ.off[k]);
    CK(R.off == SJ.len && R.tail_len == 0);
}
static void J2_neg_byte_between_records(void)
{
    NEED(sample());
    memcpy(CP, SJ.b, SJ.off[4]);
    CP[SJ.off[4]] = 0;
    memcpy(CP + SJ.off[4] + 1, SJ.b + SJ.off[4], SJ.len - SJ.off[4]);
    CK(stops(CP, SJ.len + 1, 4, J_ST_CORRUPT, J_E_MAGIC));
    CK(R.tail_off == SJ.off[4] && R.tail_len == SJ.len + 1 - SJ.off[4]);
}

/* ================= J-3 magic, version, kind ================= */
static void J3_pos_magic_version_kind(void)
{
    uint32_t k;
    NEED(sample());
    CK(walk(SJ.b, SJ.len) == SJ.n);
    for (k = 0; k < SJ.n; k++) {
        const uint8_t *p = SJ.b + SJ.off[k];
        CK(p[0] == 0x42 && p[1] == 0x4C && p[2] == 0x53 && p[3] == 0x4A && p[6] == J_FMT);
        CK(p[7] == (k ? J_KIND_ENTRY : J_KIND_HEADER) && RR[k].kind == p[7]);
    }
}
static void J3_neg_bad_magic_fmt_kind(void)
{
    static const struct { size_t at; uint8_t v; uint32_t err; } m[] = {
        {0, 0x62, J_E_MAGIC}, {3, 0x00, J_E_MAGIC}, {6, 0x02, J_E_FMT}, {6, 0x00, J_E_FMT},
        {7, 0x03, J_E_KIND},  {7, 0x00, J_E_KIND}};
    size_t i;
    NEED(sample());
    for (i = 0; i < sizeof m / sizeof m[0]; i++) {
        cpy(&SJ);
        CP[SJ.off[5] + m[i].at] = m[i].v;
        recrc(CP + SJ.off[5]);
        CK(stops(CP, SJ.len, 5, J_ST_CORRUPT, m[i].err));
    }
}

/* ================= J-4 record size ================= */
static void J4_pos_min_and_max_length(void)
{
    core_jrec_t j = jr(CORE_J_DECISION, CORE_D_PROMOTE);
    uint32_t i;
    j.nfn = 4;
    j.dur_us = 1;
    for (i = 0; i < 4; i++)
        j.win[i][2] = 100 + i;
    jb_hdr(&XJ, CORE_POLICY_FULL, 4, BA, 0);
    jb_add(&XJ, j, CORE_PROMOTE, BA, 1);
    jb_add(&XJ, j_note(CORE_N_BUSY, 1), CORE_PROMOTE, BA, 2);
    CK(XJ.ok && stops(XJ.b, XJ.len, 3, J_ST_CLEAN, J_OK));
    CK(RR[1].len == J_REC_MAX && RR[2].len == J_REC_MIN && RR[0].len == J_HDR_LEN);
    CK(jrec_eq(&RR[1].j, &XJ.j[1]));
}
static void J4_neg_length_out_of_bounds_or_inconsistent(void)
{
    static const uint32_t bad[] = {0, 1, 63, 169, 0xFFFF};
    size_t i, L;
    NEED(sample());
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        cpy(&SJ);
        p16(CP + SJ.off[5] + 4, bad[i]);
        CK(stops(CP, SJ.len, 5, J_ST_CORRUPT, J_E_LEN));
    }
    cpy(&SJ); /* within bounds but not the size its nslots defines */
    p16(CP + SJ.off[5] + 4, (uint32_t)(SJ.off[6] - SJ.off[5] + 8));
    CK(stops(CP, SJ.len, 5, J_ST_CORRUPT, J_E_LEN));
    /* an oversize length is refused before the bytes it claims are present: CORRUPT, not TORN */
    L = SJ.off[5] + J_FIXED;
    cpy(&SJ);
    p16(CP + SJ.off[5] + 4, 0xFFFF);
    CK(stops(CP, L, 5, J_ST_CORRUPT, J_E_LEN));
    CK(stops(SJ.b, L, 5, J_ST_TORN, J_E_TORN));
}

/* ================= J-5 time range ================= */
static void J5_pos_time_range_bounds(void)
{
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 0);
    jb_add(&XJ, j_note(CORE_N_BUSY, 1), CORE_IDLE, BA, J_TS_MAX);
    CK(XJ.ok && stops(XJ.b, XJ.len, 2, J_ST_CLEAN, J_OK));
    CK(RR[0].ts_us == 0 && RR[1].ts_us == J_TS_MAX);
}
static void J5_neg_time_out_of_range(void)
{
    uint8_t b[J_REC_MAX];
    core_jrec_t j = j_note(CORE_N_BUSY, 1);
    j_header_t h = {CORE_POLICY_FULL, 1, 0};
    size_t n = 1;
    uint32_t crc;
    j.rec = 1;
    j.txid = 7;
    CK(j_encode_entry(&j, CORE_IDLE, 1, 1, 0, BA, -1, b, sizeof b, &n, &crc) == J_E_TS && n == 0);
    CK(j_encode_entry(&j, CORE_IDLE, 1, 1, 0, BA, J_TS_MAX + 1, b, sizeof b, &n, &crc) == J_E_TS && n == 0);
    CK(j_encode_header(&h, BA, -1, b, sizeof b, &n, &crc) == J_E_TS && n == 0);
    NEED(sample());
    cpy(&SJ);
    p64(CP + SJ.off[5] + 32, UINT64_MAX); /* -1 */
    recrc(CP + SJ.off[5]);
    CK(stops(CP, SJ.len, 5, J_ST_CORRUPT, J_E_TS));
    cpy(&SJ);
    p64(CP + SJ.off[5] + 32, (uint64_t)J_TS_MAX + 1u);
    recrc(CP + SJ.off[5]);
    CK(stops(CP, SJ.len, 5, J_ST_CORRUPT, J_E_TS));
}

/* ================= J-6 file header first ================= */
static void J6_pos_header_first_fields(void)
{
    j_record_t x;
    NEED(sample());
    j_reader_init(&R, SJ.b, SJ.len);
    CK(j_reader_next(&R, &x) == 1);
    CK(x.kind == J_KIND_HEADER && x.seq == 0 && x.prev_crc == 0 && x.txid == 0 && x.off == 0 && x.len == J_HDR_LEN);
    CK(R.have_hdr && R.hdr.policy_mode == CORE_POLICY_FULL && R.hdr.nfn == 1 &&
       R.hdr.config_digest == UINT64_C(0x1122334455667788));
    CK(x.hdr.nfn == 1 && memcmp(x.boot_id, BA, 16) == 0 && x.ts_us == 1000);
}
static void J6_neg_headerless(void)
{
    static const struct { size_t at; uint32_t v; } m[] = {{8, 1}, {12, 5}, {40, 3}};
    size_t i;
    NEED(sample());
    CK(stops(SJ.b + SJ.off[1], SJ.len - SJ.off[1], 0, J_ST_NO_HEADER, J_E_NO_HEADER));
    CK(R.off == 0 && R.tail_off == 0 && R.tail_len == SJ.len - SJ.off[1]);
    for (i = 0; i < sizeof m / sizeof m[0]; i++) { /* seq, prev_crc, txid of the header not 0 */
        cpy(&SJ);
        p32(CP + m[i].at, m[i].v);
        recrc(CP);
        CK(stops(CP, SJ.len, 0, J_ST_NO_HEADER, J_E_HEADER));
    }
    cpy(&SJ);
    CP[60] ^= 1u; /* header CRC */
    CK(stops(CP, SJ.len, 0, J_ST_NO_HEADER, J_E_CRC));
}

/* ================= J-7 exactly one header ================= */
static void J7_pos_single_header(void)
{
    uint32_t k, nh = 0;
    NEED(sample());
    CK(walk(SJ.b, SJ.len) == SJ.n && R.status == J_ST_CLEAN);
    for (k = 0; k < SJ.n; k++)
        nh += RR[k].kind == J_KIND_HEADER;
    CK(nh == 1 && RR[0].kind == J_KIND_HEADER);
}
static void J7_neg_second_header(void)
{
    NEED(sample());
    cpy(&SJ);
    memcpy(CP + SJ.len, SJ.b, J_HDR_LEN);             /* a second header … */
    memcpy(CP + SJ.len + J_HDR_LEN, SJ.b + SJ.off[1], SJ.off[2] - SJ.off[1]); /* … and an entry after it */
    CK(stops(CP, SJ.len + J_HDR_LEN + (SJ.off[2] - SJ.off[1]), SJ.n, J_ST_DUP_HEADER, J_E_DUP_HEADER));
    CK(R.tail_off == SJ.len);
    CK(stops(CP, SJ.len + 10, SJ.n, J_ST_DUP_HEADER, J_E_DUP_HEADER)); /* the kind byte is enough */
}

/* ================= J-8 policy in the header ================= */
static void J8_pos_policy_in_header(void)
{
    jb_hdr(&XJ, CORE_POLICY_READINESS_ONLY, 2, BA, 0);
    CK(XJ.ok && stops(XJ.b, XJ.len, 1, J_ST_CLEAN, J_OK) && RR[0].hdr.policy_mode == CORE_POLICY_READINESS_ONLY);
    CK(g32(XJ.b + 44) == CORE_POLICY_READINESS_ONLY && R.hdr.nfn == 2);
    jb_hdr(&XJ, CORE_POLICY_FULL, 0, BA, 0); /* full is written too (Q-33) */
    CK(XJ.ok && XJ.len == J_HDR_LEN && g32(XJ.b + 44) == CORE_POLICY_FULL);
    CK(stops(XJ.b, XJ.len, 1, J_ST_CLEAN, J_OK) && R.hdr.policy_mode == CORE_POLICY_FULL && R.hdr.nfn == 0);
}
static void J8_neg_policy_or_nfn_out_of_range(void)
{
    uint8_t b[J_HDR_LEN];
    j_header_t h = {2, 1, 0};
    size_t n = 1;
    uint32_t crc;
    CK(j_encode_header(&h, BA, 0, b, sizeof b, &n, &crc) == J_E_HEADER && n == 0);
    h.policy_mode = CORE_POLICY_FULL;
    h.nfn = CORE_FN_MAX + 1;
    CK(j_encode_header(&h, BA, 0, b, sizeof b, &n, &crc) == J_E_HEADER && n == 0);
    NEED(sample());
    cpy(&SJ);
    p32(CP + 44, 2);
    recrc(CP);
    CK(stops(CP, SJ.len, 0, J_ST_NO_HEADER, J_E_HEADER));
    cpy(&SJ);
    p32(CP + 48, 5);
    recrc(CP);
    CK(stops(CP, SJ.len, 0, J_ST_NO_HEADER, J_E_HEADER));
}

/* ================= J-9 slot count ================= */
static void J9_pos_slot_counts(void)
{
    uint32_t k;
    CK(j_nslots(CORE_J_INTENT, CORE_K_REMOVE_PREVIOUS, 1) == 2 && j_nslots(CORE_J_DONE, CORE_K_STOP_FORCED, 1) == 4);
    CK(j_nslots(CORE_J_DECISION, CORE_D_UPDATE_REQUEST, 1) == 3 && j_nslots(CORE_J_DECISION, CORE_D_CHECK_PASSED, 1) == 2);
    CK(j_nslots(CORE_J_DECISION, CORE_D_REJECT, 1) == 3 && j_nslots(CORE_J_DECISION, CORE_D_ROLLBACK, 1) == 10);
    CK(j_nslots(CORE_J_DECISION, CORE_D_COMMIT, 1) == 4 && j_nslots(CORE_J_DECISION, CORE_D_TERMINAL, 1) == 9);
    CK(j_nslots(CORE_J_HOLD, CORE_H_ROUTE_SWITCH_FAILED, 1) == 4 && j_nslots(CORE_J_NOTE, CORE_N_COUNT - 1, 1) == 1);
    for (k = 0; k <= CORE_FN_MAX; k++)
        CK(j_nslots(CORE_J_DECISION, CORE_D_PROMOTE, k) == 2 + 3 * k);
    NEED(sample());
    for (k = 1; k < SJ.n; k++)
        CK(SJ.b[SJ.off[k] + 51] == j_nslots(SJ.j[k].type, SJ.j[k].name, 1) &&
           SJ.off[k + 1] - SJ.off[k] == 56 + 8u * SJ.b[SJ.off[k] + 51]);
}
static void J9_neg_slot_count_mismatch(void)
{
    uint8_t b[J_REC_MAX];
    core_jrec_t j = jr(CORE_J_DECISION, CORE_D_PROMOTE);
    size_t n = 1, h1;
    uint32_t crc;
    CK(j_nslots(5, 0, 1) == 0 && j_nslots(CORE_J_DECISION, 7, 1) == 0 && j_nslots(CORE_J_HOLD, 4, 1) == 0);
    CK(j_nslots(CORE_J_NOTE, CORE_N_COUNT, 1) == 0 && j_nslots(CORE_J_INTENT, 5, 1) == 0 &&
       j_nslots(CORE_J_DONE, 9, 1) == 0 && j_nslots(CORE_J_DECISION, CORE_D_PROMOTE, 5) == 0);
    /* a NOTE with two slots and a matching rec_len: J-4 holds, J-9 fails */
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 0);
    jb_add(&XJ, j_note(CORE_N_BUSY, 1), CORE_IDLE, BA, 1);
    NEED(XJ.ok && XJ.len == J_HDR_LEN + J_REC_MIN);
    memcpy(CP, XJ.b, XJ.len - 4);
    memset(CP + XJ.len - 4, 0, 8);
    p16(CP + J_HDR_LEN + 4, 72);
    CP[J_HDR_LEN + 51] = 2;
    recrc(CP + J_HDR_LEN);
    CK(stops(CP, J_HDR_LEN + 72, 1, J_ST_CORRUPT, J_E_NSLOTS));
    /* promote nfn slot differs from the header's nfn: the encoder refuses, the reader refuses */
    j.rec = 1;
    j.txid = 7;
    j.nfn = 2;
    CK(j_encode_entry(&j, CORE_PROMOTE, 1, 1, 0, BA, 0, b, sizeof b, &n, &crc) == J_E_NSLOTS && n == 0);
    jb_hdr(&XJ, CORE_POLICY_FULL, 2, BA, 0);
    jb_add(&XJ, j, CORE_PROMOTE, BA, 1);
    NEED(XJ.ok);
    memcpy(CP, XJ.b, XJ.len);
    p32(CP + 48, 1); /* header nfn 1 … */
    recrc(CP);
    p32(CP + J_HDR_LEN + 12, g32(CP + 60)); /* … chain repaired, so only the slot count is wrong */
    recrc(CP + J_HDR_LEN);
    h1 = XJ.len;
    CK(stops(CP, h1, 1, J_ST_CORRUPT, J_E_NSLOTS));
}

/* ================= J-10 enumeration ranges ================= */
static void J10_pos_enum_boundaries(void)
{
    core_jrec_t j;
    uint32_t k;
    jb_hdr(&XJ, CORE_POLICY_FULL, 2, BA, 0);
    j = jr(CORE_J_HOLD, CORE_H_ROUTE_SWITCH_FAILED);
    j.what_cls = CORE_WHAT_SIG;
    j.what = CORE_SIG_MODE;
    j.fn = 1;
    j.reason = CORE_R_COUNT - 1;
    jb_add(&XJ, j, CORE_ATTENTION, BA, 1);
    jb_add(&XJ, j_note(CORE_N_COUNT - 1, 0xFFFFFFFFu), CORE_ATTENTION, BA, 2);
    jb_add(&XJ, j_done(CORE_K_STOP_FORCED, 0xFFFFFFFFu, CORE_RES_UNAVAILABLE, CORE_CAUSE_TIMEOUT), CORE_IDLE, BA, 3);
    jb_add(&XJ, j_intent(CORE_K_REMOVE_PREVIOUS, 0), CORE_WATCH, BA, 4);
    j = jr(CORE_J_DECISION, CORE_D_ROLLBACK);
    j.reason = CORE_R_COUNT - 1;
    j.what_cls = CORE_WHAT_KIND;
    j.what = CORE_K_STOP_FORCED;
    j.m1 = INT64_MIN;
    j.m2 = INT64_MAX;
    j.contain = CORE_CT_TIMEOUT;
    j.route = CORE_RT_TIMEOUT;
    j.stop = CORE_SP_TIMEOUT;
    jb_add(&XJ, j, CORE_ROLLBACK, BA, 5);
    j = jr(CORE_J_DECISION, CORE_D_TERMINAL);
    j.outcome = CORE_ATTENTION;
    j.contain = CORE_CT_TIMEOUT;
    j.route = CORE_RT_TIMEOUT;
    j.stop = CORE_SP_TIMEOUT;
    j.route_short = CORE_CAUSE_TIMEOUT;
    j.stop_short = CORE_CAUSE_TIMEOUT;
    j.left = 3;
    j.ignored = (uint64_t)INT64_MAX;
    j.suppressed = (uint64_t)INT64_MAX;
    jb_add(&XJ, j, CORE_ATTENTION, BA, 6);
    j = jr(CORE_J_DECISION, CORE_D_COMMIT);
    j.dur_us = INT64_MIN;
    j.offcpu = 0xFFFFFFFFu;
    j.ignored = 0;
    j.suppressed = 1;
    jb_add(&XJ, j, CORE_COMMITTED, BA, 7);
    j = jr(CORE_J_DECISION, CORE_D_REJECT);
    j.reason = CORE_R_NONE;
    jb_add(&XJ, j, CORE_REJECTED, BA, 8);
    CK(XJ.ok && stops(XJ.b, XJ.len, XJ.n, J_ST_CLEAN, J_OK));
    for (k = 1; k < XJ.n; k++)
        CK(jrec_eq(&RR[k].j, &XJ.j[k]) && RR[k].state == XJ.st[k]);
}
static void J10_neg_enum_out_of_range(void)
{
    enum { F_STATE, F_TYPE, F_NAME, F_RESULT, F_CAUSE, F_REASON, F_WCLS, F_WSIG, F_WKIND, F_WNONE, F_FN, F_CONTAIN,
           F_ROUTE, F_STOP, F_OUTCOME, F_RSHORT, F_SSHORT, F_LEFT, F_IGN, F_SUP, F_AID, F_N };
    uint8_t b[J_REC_MAX];
    int f;
    for (f = 0; f < F_N; f++) {
        core_jrec_t j = jr(CORE_J_DECISION, CORE_D_TERMINAL);
        uint32_t state = CORE_ATTENTION;
        size_t n = 1;
        uint32_t crc;
        int rc;
        j.outcome = CORE_ROLLED_BACK;
        switch (f) {
        case F_STATE: state = CORE_STATE_COUNT; break;
        case F_TYPE: j.type = 5; break;
        case F_NAME: j.name = CORE_D_TERMINAL + 1; break;
        case F_RESULT: j = j_done(CORE_K_IMPORT, 1, CORE_RES_UNAVAILABLE + 1, 0); break;
        case F_CAUSE: j = j_done(CORE_K_IMPORT, 1, 0, CORE_CAUSE_TIMEOUT + 1); break;
        case F_REASON: j = jr(CORE_J_HOLD, CORE_H_PRECONDITION); j.reason = CORE_R_COUNT; break;
        case F_WCLS: j = jr(CORE_J_HOLD, CORE_H_PRECONDITION); j.what_cls = 3; break;
        case F_WSIG: j = jr(CORE_J_HOLD, CORE_H_UNKNOWN); j.what_cls = CORE_WHAT_SIG; j.what = 6; break;
        case F_WKIND: j = jr(CORE_J_HOLD, CORE_H_UNKNOWN); j.what_cls = CORE_WHAT_KIND; j.what = 9; break;
        case F_WNONE: j = jr(CORE_J_HOLD, CORE_H_UNKNOWN); j.what = 1; break;
        case F_FN: j = jr(CORE_J_HOLD, CORE_H_UNKNOWN); j.what_cls = CORE_WHAT_SIG; j.what = CORE_SIG_FN; j.fn = 1; break;
        case F_CONTAIN: j.contain = CORE_CT_TIMEOUT + 1; break;
        case F_ROUTE: j.route = CORE_RT_TIMEOUT + 1; break;
        case F_STOP: j.stop = CORE_SP_TIMEOUT + 1; break;
        case F_OUTCOME: j.outcome = CORE_COMMITTED; break;
        case F_RSHORT: j.route_short = CORE_CAUSE_TIMEOUT + 1; break;
        case F_SSHORT: j.stop_short = CORE_CAUSE_TIMEOUT + 1; break;
        case F_LEFT: j.left = 4; break;
        case F_IGN: j.ignored = (uint64_t)INT64_MAX + 1u; break;
        case F_SUP: j.suppressed = UINT64_MAX; break;
        default: j = j_intent(CORE_K_STOP_GRACEFUL, 1); break; /* F_AID: a rollback kind is never INTENTed */
        }
        j.rec = 1;
        j.txid = 7;
        memset(b, 0xEE, sizeof b);
        rc = j_encode_entry(&j, state, 1, 1, 0, BA, 0, b, sizeof b, &n, &crc);
        if (rc != J_E_ENUM || n != 0 || b[0] != 0xEE)
            printf("    case %d: rc %s n %zu\n", f, j_err_name(rc), n);
        CK(rc == J_E_ENUM && n == 0 && b[0] == 0xEE);
    }
    NEED(sample()); /* the reader: rollback record 9, slot `contain` (slot 7 at 52 + 7·8) = 6 */
    cpy(&SJ);
    p64(CP + SJ.off[9] + 52 + 7 * 8, 6);
    recrc(CP + SJ.off[9]);
    CK(stops(CP, SJ.len, 9, J_ST_CORRUPT, J_E_ENUM));
    cpy(&SJ); /* state byte 13 */
    CP[SJ.off[3] + 50] = CORE_STATE_COUNT;
    recrc(CP + SJ.off[3]);
    CK(stops(CP, SJ.len, 3, J_ST_CORRUPT, J_E_ENUM));
    cpy(&SJ); /* a u32 slot above 2^32 − 1: check_passed u2 */
    p64(CP + SJ.off[2] + 52 + 8, UINT64_C(0x100000000));
    recrc(CP + SJ.off[2]);
    CK(stops(CP, SJ.len, 2, J_ST_CORRUPT, J_E_ENUM));
}

/* ================= J-11 name = kind ================= */
static void J11_pos_name_equals_kind(void)
{
    uint32_t k, n = 0;
    NEED(sample());
    CK(walk(SJ.b, SJ.len) == SJ.n);
    for (k = 1; k < SJ.n; k++)
        if (RR[k].j.type == CORE_J_INTENT || RR[k].j.type == CORE_J_DONE) {
            CK(RR[k].j.name == RR[k].j.kind && g32(SJ.b + SJ.off[k] + 52) == SJ.b[SJ.off[k] + 49]);
            n++;
        }
    CK(n == 5);
}
static void J11_neg_name_differs_from_kind(void)
{
    uint8_t b[J_REC_MAX];
    core_jrec_t j = j_intent(CORE_K_IMPORT, 1);
    size_t n = 1;
    uint32_t crc;
    j.kind = CORE_K_STAGE;
    j.rec = 1;
    j.txid = 7;
    CK(j_encode_entry(&j, CORE_IMPORT, 1, 1, 0, BA, 0, b, sizeof b, &n, &crc) == J_E_NAME && n == 0);
    NEED(sample());
    cpy(&SJ);
    p64(CP + SJ.off[3] + 52, CORE_K_STAGE); /* INTENT import with kind slot = stage */
    recrc(CP + SJ.off[3]);
    CK(stops(CP, SJ.len, 3, J_ST_CORRUPT, J_E_NAME));
}

/* ================= J-12 CRC-32C ================= */
static void J12_pos_crc32c_check_value(void)
{
    uint32_t k;
    CK(j_crc32c((const uint8_t *)"123456789", 9) == 0xE3069283u);
    CK(j_crc32c((const uint8_t *)"", 0) == 0u);
    NEED(sample());
    CK(walk(SJ.b, SJ.len) == SJ.n);
    for (k = 0; k < SJ.n; k++)
        CK(RR[k].crc == g32(SJ.b + SJ.off[k + 1] - 4) &&
           RR[k].crc == j_crc32c(SJ.b + SJ.off[k], SJ.off[k + 1] - SJ.off[k] - 4));
}
static void J12_neg_crc_mismatch_refused(void)
{
    CK(j_crc32c((const uint8_t *)"123456789", 9) != 0xCBF43926u); /* not CRC-32/IEEE */
    NEED(sample());
    cpy(&SJ);
    CP[SJ.off[7] - 1] ^= 0x80u; /* last CRC byte of record 6 */
    CK(stops(CP, SJ.len, 6, J_ST_CORRUPT, J_E_CRC));
    cpy(&SJ);
    CP[SJ.off[6] + 53] ^= 0x01u; /* record 6 (promote): a dur_us byte (any i64 is valid), CRC not recomputed */
    CK(stops(CP, SJ.len, 6, J_ST_CORRUPT, J_E_CRC));
}

/* ================= J-13 chain ================= */
static void J13_pos_chain_links(void)
{
    uint32_t k;
    NEED(sample());
    CK(walk(SJ.b, SJ.len) == SJ.n && RR[0].prev_crc == 0);
    for (k = 1; k < SJ.n; k++)
        CK(RR[k].prev_crc == RR[k - 1].crc);
}
static void J13_neg_chain_break_every_position(void)
{
    uint32_t k;
    int bad = 0;
    NEED(sample());
    for (k = 1; k < SJ.n; k++) {
        cpy(&SJ);
        p32(CP + SJ.off[k] + 12, g32(CP + SJ.off[k] + 12) ^ 1u);
        recrc(CP + SJ.off[k]); /* own CRC valid: only the link is broken */
        if (!stops(CP, SJ.len, k, J_ST_CORRUPT, J_E_CHAIN) || R.tail_off != SJ.off[k])
            bad++;
    }
    CK(bad == 0);
    /* two records swapped: the link breaks at the first of them */
    memcpy(CP, SJ.b, SJ.off[4]);
    memcpy(CP + SJ.off[4], SJ.b + SJ.off[5], SJ.off[6] - SJ.off[5]);
    memcpy(CP + SJ.off[4] + (SJ.off[6] - SJ.off[5]), SJ.b + SJ.off[4], SJ.off[5] - SJ.off[4]);
    CK(walk(CP, SJ.off[6]) == 4 && R.status == J_ST_CORRUPT);
}

/* ================= J-14 configuration digest ================= */
static void J14_pos_config_digest_known_answers(void)
{
    core_config_t c = th_cfg();
    core_profile_t p1[1], p2[2];
    p1[0] = th_mirror();
    p2[0] = th_lka();
    p2[1] = th_mirror();
    CK(j_fnv1a64(J_FNV_BASIS, (const uint8_t *)"", 0) == UINT64_C(0xcbf29ce484222325));
    CK(j_fnv1a64(J_FNV_BASIS, (const uint8_t *)"a", 1) == UINT64_C(0xaf63dc4c8601ec8c));
    /* tests/scripts/journal_digest_kat.py */
    CK(j_config_digest(&c, p1, 0) == UINT64_C(0xfd11245e45bcba68));
    CK(j_config_digest(&c, p1, 1) == UINT64_C(0x9d7a24d1d1e538cc));
    CK(j_config_digest(&c, p2, 2) == UINT64_C(0xb1895a531cd601d8));
}
static void J14_neg_every_field_changes_digest(void)
{
    core_config_t c = th_cfg(), c2;
    core_profile_t p[2], q[2];
    uint32_t a[16], pa[13];
    uint64_t base;
    int i, same = 0;
    typedef char cfg_is_16_u32[sizeof(core_config_t) == sizeof a ? 1 : -1];
    typedef char prof_is_13_u32[sizeof(core_profile_t) == sizeof pa ? 1 : -1];
    (void)sizeof(cfg_is_16_u32);
    (void)sizeof(prof_is_13_u32);
    p[0] = th_lka();
    p[1] = th_mirror();
    base = j_config_digest(&c, p, 2);
    for (i = 0; i < 16; i++) {
        memcpy(a, &c, sizeof a);
        a[i] ^= 1u;
        memcpy(&c2, a, sizeof a);
        same += j_config_digest(&c2, p, 2) == base;
    }
    for (i = 0; i < 26; i++) {
        memcpy(q, p, sizeof q);
        memcpy(pa, &q[i / 13], sizeof pa);
        pa[i % 13] ^= 1u;
        memcpy(&q[i / 13], pa, sizeof pa);
        same += j_config_digest(&c, q, 2) == base;
    }
    CK(same == 0);
    CK(j_config_digest(&c, p, 1) != base);
    q[0] = p[1]; /* order matters */
    q[1] = p[0];
    CK(j_config_digest(&c, q, 2) != base);
    CK(j_config_digest(NULL, p, 2) == 0 && j_config_digest(&c, NULL, 1) == 0 &&
       j_config_digest(&c, p, CORE_FN_MAX + 1) == 0);
}

/* ================= J-15 seq ================= */
static void J15_pos_seq_strictly_increasing(void)
{
    uint32_t k;
    NEED(sample());
    CK(walk(SJ.b, SJ.len) == SJ.n);
    for (k = 0; k < SJ.n; k++)
        CK(RR[k].seq == k);
}
static void J15_neg_seq_gap_repeat_decrease(void)
{
    static const uint32_t bad[] = {7, 5, 4, 0, 0xFFFFFFFFu};
    size_t i;
    NEED(sample());
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        cpy(&SJ);
        p32(CP + SJ.off[6] + 8, bad[i]);
        recrc(CP + SJ.off[6]);
        CK(stops(CP, SJ.len, 6, J_ST_CORRUPT, J_E_SEQ));
    }
}

/* ================= J-16 txid ================= */
static void J16_pos_txid_non_decreasing(void)
{
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 0);
    jb_add(&XJ, j_note(CORE_N_BUSY, 1), CORE_IDLE, BA, 1);
    jb_add(&XJ, j_note(CORE_N_BUSY, 2), CORE_IDLE, BA, 2);
    XJ.txid = 8;
    XJ.next_rec = 1;
    jb_add(&XJ, j_note(CORE_N_BUSY, 3), CORE_IDLE, BA, 3);
    CK(XJ.ok && stops(XJ.b, XJ.len, 4, J_ST_CLEAN, J_OK));
    CK(RR[1].txid == 7 && RR[2].txid == 7 && RR[3].txid == 8 && RR[3].j.rec == 1);
}
static void J16_neg_txid_decrease_or_zero(void)
{
    uint8_t b[J_REC_MAX];
    core_jrec_t j = j_note(CORE_N_BUSY, 1);
    size_t n = 1;
    uint32_t crc;
    NEED(sample());
    cpy(&SJ);
    p32(CP + SJ.off[6] + 40, 6); /* txid 6 after 7 */
    recrc(CP + SJ.off[6]);
    CK(stops(CP, SJ.len, 6, J_ST_CORRUPT, J_E_TXID));
    cpy(&SJ);
    p32(CP + SJ.off[1] + 40, 0); /* entry txid 0 */
    recrc(CP + SJ.off[1]);
    CK(stops(CP, SJ.len, 1, J_ST_CORRUPT, J_E_TXID));
    j.rec = 1; /* encoder: txid 0; writer: a lower txid */
    j.txid = 0;
    CK(j_encode_entry(&j, CORE_IDLE, 1, 1, 0, BA, 0, b, sizeof b, &n, &crc) == J_E_TXID && n == 0);
    j.txid = 6;
    j.rec = 13;
    CK(j_writer_entry(&SJ.w, &j, CORE_IDLE, BA, 20000, b, sizeof b, &n) == J_E_TXID && n == 0);
}

/* ================= J-17 rec ================= */
static void J17_pos_rec_contiguous_within_txid(void)
{
    core_jrec_t j = j_note(CORE_N_BUSY, 1);
    uint32_t k;
    NEED(sample());
    CK(walk(SJ.b, SJ.len) == SJ.n);
    for (k = 1; k < SJ.n; k++)
        CK(RR[k].j.rec == k);
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 0); /* the first entry of a transaction may have any rec ≥ 1 */
    j.rec = 5;
    jb_add(&XJ, j, CORE_IDLE, BA, 1);
    jb_add(&XJ, j_note(CORE_N_BUSY, 2), CORE_IDLE, BA, 2);
    CK(XJ.ok && stops(XJ.b, XJ.len, 3, J_ST_CLEAN, J_OK) && RR[1].j.rec == 5 && RR[2].j.rec == 6);
}
static void J17_neg_rec_gap_repeat_decrease(void)
{
    static const uint32_t bad[] = {7, 5, 4, 0};
    uint8_t b[J_REC_MAX];
    core_jrec_t j = j_note(CORE_N_BUSY, 1);
    size_t i, n = 1;
    NEED(sample());
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        cpy(&SJ);
        p32(CP + SJ.off[6] + 44, bad[i]);
        recrc(CP + SJ.off[6]);
        CK(stops(CP, SJ.len, 6, J_ST_CORRUPT, J_E_REC));
    }
    j.txid = 7;
    j.rec = 14; /* the sample's last rec is 12 */
    CK(j_writer_entry(&SJ.w, &j, CORE_IDLE, BA, 20000, b, sizeof b, &n) == J_E_REC && n == 0);
    j.rec = 0;
    CK(j_encode_entry(&j, CORE_IDLE, 1, 1, 0, BA, 0, b, sizeof b, &n, NULL) == J_E_REC && n == 0);
}

/* ================= J-18 time order ================= */
static void J18_pos_time_order(void)
{
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 500);
    jb_add(&XJ, j_note(CORE_N_BUSY, 1), CORE_IDLE, BA, 500); /* equal */
    jb_add(&XJ, j_note(CORE_N_BUSY, 2), CORE_IDLE, BB, 5);   /* another boot: no order */
    jb_add(&XJ, j_note(CORE_N_BUSY, 3), CORE_IDLE, BA, 400); /* BA again after BB: compared with BB only */
    CK(XJ.ok && stops(XJ.b, XJ.len, 4, J_ST_CLEAN, J_OK));
    CK(memcmp(RR[2].boot_id, BB, 16) == 0 && RR[2].ts_us == 5);
}
static void J18_neg_time_decrease_same_boot(void)
{
    uint8_t b[J_REC_MAX];
    core_jrec_t j = j_note(CORE_N_BUSY, 1);
    size_t n = 1;
    NEED(sample());
    cpy(&SJ);
    p64(CP + SJ.off[6] + 32, 5999); /* record 5 has 6000 */
    recrc(CP + SJ.off[6]);
    CK(stops(CP, SJ.len, 6, J_ST_CORRUPT, J_E_TIME));
    j.txid = 7;
    j.rec = 13;
    CK(j_writer_entry(&SJ.w, &j, CORE_IDLE, BA, 12999, b, sizeof b, &n) == J_E_TIME && n == 0);
}

/* ================= J-19 reader contract ================= */
static void J19_pos_bounded_work_exact_buffer(void)
{
    uint8_t *h;
    NEED(sample());
    h = malloc(SJ.len); /* exactly len bytes: ASan reports any read past the end */
    if (!h) {
        CK(0);
        return;
    }
    memcpy(h, SJ.b, SJ.len);
    CK(stops(h, SJ.len, SJ.n, J_ST_CLEAN, J_OK));
    CK(R.work > 0 && R.work <= 2u * SJ.len);
    free(h);
}
static void J19_neg_work_stops_at_first_bad_record(void)
{
    static uint8_t big[J_HDR_LEN + 400 * 64];
    size_t r1, n = J_HDR_LEN, i;
    NEED(sample());
    r1 = SJ.off[2] - SJ.off[1];
    memcpy(big, SJ.b, J_HDR_LEN);
    for (i = 0; i < 400 && n + r1 <= sizeof big; i++, n += r1)
        memcpy(big + n, SJ.b + SJ.off[1], r1); /* the second copy repeats seq 1 */
    CK(stops(big, n, 2, J_ST_CORRUPT, J_E_SEQ));
    CK(R.work <= 2u * (J_HDR_LEN + 2 * r1));
}

/* ================= J-20 prefix rule ================= */
static void J20_pos_trusted_prefix_and_tail(void)
{
    NEED(sample());
    cpy(&SJ);
    memset(CP + SJ.len, 0xA5, 100);
    CK(stops(CP, SJ.len + 100, SJ.n, J_ST_CORRUPT, J_E_MAGIC));
    CK(R.off == SJ.len && R.tail_off == SJ.len && R.tail_len == 100);
}
static void J20_neg_valid_records_after_bad_one_not_returned(void)
{
    uint32_t k, after = 0;
    NEED(sample());
    cpy(&SJ);
    CP[SJ.off[4] + 53] ^= 0x10u; /* record 4 broken; records 5 … 12 keep valid CRCs */
    CK(j_crc32c(CP + SJ.off[5], SJ.off[6] - SJ.off[5] - 4) == g32(CP + SJ.off[6] - 4));
    CK(walk(CP, SJ.len) == 4 && R.status == J_ST_CORRUPT && R.tail_off == SJ.off[4]);
    for (k = 0; k < 4; k++)
        after += RR[k].off >= SJ.off[4];
    CK(after == 0);
}

/* ================= J-21 stop status ================= */
static void J21_pos_clean_empty_torn(void)
{
    NEED(sample());
    CK(stops(SJ.b, 0, 0, J_ST_EMPTY, J_OK));
    CK(stops(SJ.b, SJ.len, SJ.n, J_ST_CLEAN, J_OK));
    CK(stops(SJ.b, SJ.off[5] + 20, 5, J_ST_TORN, J_E_TORN));  /* inside the fixed part */
    CK(stops(SJ.b, SJ.off[5] + 50, 5, J_ST_TORN, J_E_TORN));  /* inside the entry */
    CK(stops(SJ.b, 10, 0, J_ST_TORN, J_E_TORN));               /* inside the header */
    CK(R.tail_off == 0 && R.tail_len == 10);
}
static void J21_neg_corrupt_is_not_torn(void)
{
    NEED(sample());
    cpy(&SJ);
    CP[SJ.off[6] - 1] ^= 1u; /* complete record 5, bad CRC */
    CK(stops(CP, SJ.len, 5, J_ST_CORRUPT, J_E_CRC));
    cpy(&SJ);
    CP[SJ.off[5] + 1] = 'X'; /* incomplete record whose present bytes are inconsistent */
    CK(stops(CP, SJ.off[5] + 3, 5, J_ST_CORRUPT, J_E_MAGIC));
    cpy(&SJ);
    CP[7] = J_KIND_ENTRY; /* incomplete first record that is an entry */
    CK(stops(CP, 20, 0, J_ST_NO_HEADER, J_E_NO_HEADER));
}

/* ================= J-22 never a bad record, never past the first (sweeps) ================= */
static void J22_pos_truncation_every_offset(void)
{
    size_t L, bad = 0;
    NEED(sample());
    for (L = 0; L <= SJ.len; L++) {
        uint8_t *h = malloc(L ? L : 1);
        uint32_t k, want = 0, got, st;
        if (!h) {
            CK(0);
            return;
        }
        memcpy(h, SJ.b, L);
        while (want < SJ.n && SJ.off[want + 1] <= L)
            want++;
        st = L == 0 ? J_ST_EMPTY : SJ.off[want] == L ? J_ST_CLEAN : J_ST_TORN;
        got = walk(h, L);
        if (got != want || R.status != st || R.off != SJ.off[want] || R.tail_len != L - SJ.off[want])
            bad++;
        for (k = 0; k < got && k < want; k++)
            if (RR[k].off != SJ.off[k] || (k && !jrec_eq(&RR[k].j, &SJ.j[k])))
                bad++;
        free(h);
    }
    if (bad)
        printf("    %zu truncation offsets wrong\n", bad);
    CK(bad == 0);
}
static void J22_neg_bit_flip_every_bit(void)
{
    size_t bit, bad = 0, nflip = 0;
    NEED(sample());
    for (bit = 0; bit < SJ.len * 8; bit++) {
        size_t at = bit / 8;
        uint32_t k = 0, got, i;
        while (SJ.off[k + 1] <= at)
            k++;
        cpy(&SJ);
        CP[at] ^= (uint8_t)(1u << (bit % 8));
        got = walk(CP, SJ.len);
        nflip++;
        /* the flipped record and everything after it are refused; the records before it are returned */
        if (got != k || R.status == J_ST_CLEAN || R.status == J_ST_WALKING || R.tail_off != SJ.off[k])
            bad++;
        for (i = 0; i < got; i++)
            if (j_crc32c(CP + RR[i].off, RR[i].len - 4) != RR[i].crc || RR[i].crc != g32(CP + RR[i].off + RR[i].len - 4))
                bad++;
    }
    if (bad)
        printf("    %zu of %zu bit flips wrong\n", bad, nflip);
    CK(bad == 0 && nflip == SJ.len * 8);
}

/* ================= J-23 iterator ================= */
static void J23_pos_iterator_in_order(void)
{
    j_record_t x;
    uint32_t k = 0;
    size_t last = 0;
    int order = 1;
    NEED(sample());
    j_reader_init(&R, SJ.b, SJ.len);
    CK(R.status == J_ST_WALKING && !R.have_hdr);
    while (j_reader_next(&R, &x)) {
        if (k && x.off <= last)
            order = 0;
        if (k == 0)
            CK(R.have_hdr && R.hdr.nfn == 1);
        last = x.off;
        k++;
    }
    CK(order && k == SJ.n && R.nrec == SJ.n && R.status == J_ST_CLEAN);
    CK(j_reader_next(&R, &x) == 0 && R.status == J_ST_CLEAN && R.nrec == SJ.n); /* stays ended */
}
static void J23_neg_null_arguments(void)
{
    j_record_t x;
    NEED(sample());
    CK(j_reader_next(NULL, &x) == 0);
    j_reader_init(&R, SJ.b, SJ.len);
    CK(j_reader_next(&R, NULL) == 0 && R.status == J_ST_CORRUPT && R.err == J_E_ARG && R.nrec == 0);
    j_reader_init(&R, NULL, 10);
    CK(j_reader_next(&R, &x) == 0 && R.status == J_ST_CORRUPT && R.err == J_E_ARG);
    j_reader_init(&R, NULL, 0);
    CK(j_reader_next(&R, &x) == 0 && R.status == J_ST_EMPTY);
}

/* ================= J-24 append-only, append at the end of the trusted prefix ================= */
static void J24_pos_append_after_truncating_tail(void)
{
    j_writer_t w;
    core_jrec_t j = j_note(CORE_N_BUSY, 99);
    size_t L, n = 0;
    NEED(sample());
    L = SJ.off[SJ.n - 1] + 30; /* the last record is torn */
    cpy(&SJ);
    CK(stops(CP, L, SJ.n - 1, J_ST_TORN, J_E_TORN));
    CK(j_writer_resume(&w, &R) == J_OK);
    j.txid = 7;
    j.rec = SJ.j[SJ.n - 2].rec + 1;
    L = R.off; /* truncate to valid_len, then append */
    CK(j_writer_entry(&w, &j, CORE_ROLLED_BACK, BA, 20000, CP + L, sizeof CP - L, &n) == J_OK);
    CK(stops(CP, L + n, SJ.n, J_ST_CLEAN, J_OK) && RR[SJ.n - 1].j.ref == 99 && RR[SJ.n - 1].seq == SJ.n - 1);
}
static void J24_neg_append_behind_torn_tail_hidden(void)
{
    j_writer_t w;
    core_jrec_t j = j_note(CORE_N_BUSY, 99);
    size_t L, n = 0;
    NEED(sample());
    L = SJ.off[SJ.n - 1] + 30;
    cpy(&SJ);
    CK(walk(CP, L) == SJ.n - 1 && j_writer_resume(&w, &R) == J_OK);
    j.txid = 7;
    j.rec = SJ.j[SJ.n - 2].rec + 1;
    CK(j_writer_entry(&w, &j, CORE_ROLLED_BACK, BA, 20000, CP + L, sizeof CP - L, &n) == J_OK); /* not truncated */
    CK(walk(CP, L + n) == SJ.n - 1 && R.status == J_ST_CORRUPT && R.tail_off == SJ.off[SJ.n - 1]);
    j_reader_init(&R, SJ.b, SJ.len); /* resume refuses a walk that has not ended, or one without a header */
    CK(j_writer_resume(&w, &R) == J_E_ARG);
    CK(walk(SJ.b + SJ.off[1], SJ.len - SJ.off[1]) == 0 && j_writer_resume(&w, &R) == J_E_ARG);
}

/* ================= J-25 encoder ================= */
static jb_t CJ; /* real core output, journalled by the hook */
static void journal_hook(const core_state_t *before, const core_event_t *ev, int64_t now)
{
    uint32_t i;
    (void)before;
    (void)ev;
    for (i = 0; i < T->out.n_act && i < CORE_ACT_CAP_MAX; i++)
        if (T->out.act[i].cls == CORE_ACT_J)
            jb_add(&CJ, T->out.act[i].j, T->st.state, BA, now);
}
static void core_round_trip(uint32_t *nrec)
{
    uint32_t k;
    th_hook = NULL;
    CK(CJ.ok && stops(CJ.b, CJ.len, CJ.n, J_ST_CLEAN, J_OK));
    for (k = 1; k < CJ.n && k < R.nrec; k++)
        CK(jrec_eq(&RR[k].j, &CJ.j[k]) && RR[k].state == CJ.st[k]);
    *nrec += CJ.n - 1;
}
static void J25_pos_real_core_output_round_trip(void)
{
    core_manifest_t m = th_m1();
    uint32_t nrec = 0;
    /* Example 3 (SPEC §14.3): WATCH rollback with E-MIRROR (the helper drives every step from START) */
    CK(th_init_mirror() == CORE_OK);
    jb_hdr(&CJ, CORE_POLICY_FULL, 1, BA, 0);
    th_hook = journal_hook;
    th_watch_rollback();
    core_round_trip(&nrec);
    /* Example 2: VALIDATE rollback with E-LKA */
    CK(th_init_lka() == CORE_OK);
    jb_hdr(&CJ, CORE_POLICY_FULL, 1, BA, 0);
    th_hook = journal_hook;
    th_validate_rollback();
    core_round_trip(&nrec);
    /* a rejection (CHECK target mismatch) */
    CK(th_init_mirror() == CORE_OK);
    jb_hdr(&CJ, CORE_POLICY_FULL, 1, BA, 0);
    th_hook = journal_hook;
    CK(S(1000, e_start(&m)) == CORE_OK);
    CK(S(2000, e_check(0, 1, 1, CORE_MODE_PARKED, 1, 2000)) == CORE_OK);
    CK(T->st.state == CORE_REJECTED);
    core_round_trip(&nrec);
    printf("    %u core records journalled and read back\n", nrec);
    CK(nrec >= 20);
}
static void J25_neg_invalid_record_refused_nothing_written(void)
{
    uint8_t b[J_REC_MAX];
    core_jrec_t j = j_note(CORE_N_BUSY, 1);
    size_t n = 1, i, untouched = 0;
    uint32_t crc;
    j.rec = 1;
    j.txid = 7;
    memset(b, 0xEE, sizeof b);
    CK(j_encode_entry(&j, CORE_STATE_COUNT, 1, 1, 0, BA, 0, b, sizeof b, &n, &crc) == J_E_ENUM && n == 0);
    CK(j_encode_entry(&j, CORE_IDLE, 1, 1, 0, BA, 0, b, J_REC_MIN - 1, &n, &crc) == J_E_CAP && n == 0);
    CK(j_encode_entry(NULL, CORE_IDLE, 1, 1, 0, BA, 0, b, sizeof b, &n, &crc) == J_E_ARG && n == 0);
    CK(j_encode_entry(&j, CORE_IDLE, 1, 1, 0, NULL, 0, b, sizeof b, &n, &crc) == J_E_ARG && n == 0);
    CK(j_encode_entry(&j, CORE_IDLE, 1, 1, 0, BA, 0, NULL, sizeof b, &n, &crc) == J_E_ARG && n == 0);
    for (i = 0; i < sizeof b; i++)
        untouched += b[i] == 0xEE;
    CK(untouched == sizeof b);
    CK(j_encode_entry(&j, CORE_IDLE, 1, 1, 0, BA, 0, b, sizeof b, &n, &crc) == J_OK && n == J_REC_MIN);
}

/* ================= J-26 durability at the core boundary ================= */
static void J26_pos_jd_only_after_fsync(void)
{
    j_sync_t s;
    uint32_t d = 9, r = 9;
    j_sync_init(&s);
    CK(j_sync_write(&s, 3, 1, &d, &r) == J_OK && d == J_DELIVER_NONE);
    CK(j_sync_write(&s, 4, 1, &d, &r) == J_OK && d == J_DELIVER_NONE);
    CK(j_sync_fsync(&s, 1, &d, &r) == J_OK && d == J_DELIVER_JD && r == 4); /* prefix: 3 and 4 */
    CK(j_sync_fsync(&s, 1, &d, &r) == J_OK && d == J_DELIVER_NONE);          /* nothing pending */
    CK(j_sync_write(&s, 5, 1, &d, &r) == J_OK && d == J_DELIVER_NONE);
    CK(j_sync_fsync(&s, 1, &d, &r) == J_OK && d == J_DELIVER_JD && r == 5 && s.durable_rec == 5);
}
static void J26_neg_no_jd_without_fsync_or_after_failure(void)
{
    j_sync_t s;
    uint32_t d = 9, r = 9;
    j_sync_init(&s); /* written, never synced: nothing */
    CK(j_sync_write(&s, 3, 1, &d, &r) == J_OK && d == J_DELIVER_NONE && s.durable_rec == 0);
    CK(j_sync_write(&s, 4, 1, &d, &r) == J_OK && d == J_DELIVER_NONE);
    CK(j_sync_fsync(&s, 0, &d, &r) == J_OK && d == J_DELIVER_JF && r == 3); /* failed fsync: lowest not durable */
    CK(j_sync_write(&s, 5, 1, &d, &r) == J_E_STATE && d == J_DELIVER_NONE); /* broken: one JF only */
    CK(j_sync_fsync(&s, 1, &d, &r) == J_E_STATE && d == J_DELIVER_NONE);    /* never JD again */
    j_sync_init(&s); /* a failed write */
    CK(j_sync_write(&s, 1, 1, &d, &r) == J_OK && j_sync_fsync(&s, 1, &d, &r) == J_OK && d == J_DELIVER_JD);
    CK(j_sync_write(&s, 2, 0, &d, &r) == J_OK && d == J_DELIVER_JF && r == 2);
    CK(j_sync_fsync(&s, 1, &d, &r) == J_E_STATE && d == J_DELIVER_NONE && s.durable_rec == 1);
    CK(j_sync_write(NULL, 1, 1, &d, &r) == J_E_ARG && j_sync_fsync(&s, 1, NULL, &r) == J_E_ARG);
}

/* ================= J-27 JD / JF carry the core's rec ================= */
static void J27_pos_jd_carries_core_rec(void)
{
    j_sync_t s;
    core_jrec_t j = j_note(CORE_N_BUSY, 1);
    uint32_t d, r;
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 0);
    j.rec = 5;
    jb_add(&XJ, j, CORE_IDLE, BA, 1);
    CK(XJ.ok && walk(XJ.b, XJ.len) == 2 && RR[1].seq == 1 && RR[1].j.rec == 5);
    j_sync_init(&s);
    CK(j_sync_write(&s, RR[1].j.rec, 1, &d, &r) == J_OK && j_sync_fsync(&s, 1, &d, &r) == J_OK);
    CK(d == J_DELIVER_JD && r == 5);
}
static void J27_neg_rec_zero_or_not_increasing_refused(void)
{
    j_sync_t s;
    uint32_t d, r;
    j_sync_init(&s);
    CK(j_sync_write(&s, 0, 1, &d, &r) == J_E_REC);
    CK(j_sync_write(&s, 5, 1, &d, &r) == J_OK);
    CK(j_sync_write(&s, 5, 1, &d, &r) == J_E_REC && j_sync_write(&s, 4, 1, &d, &r) == J_E_REC);
    CK(j_sync_fsync(&s, 1, &d, &r) == J_OK && d == J_DELIVER_JD && r == 5);
}

/* ================= J-28 recovery input ================= */
static void rec_journal(jb_t *x, int with_start_done)
{
    core_jrec_t j;
    jb_hdr(x, CORE_POLICY_READINESS_ONLY, 1, BA, 100);
    jb_add(x, j_intent(CORE_K_IMPORT, 1), CORE_IMPORT, BA, 200);
    jb_add(x, j_done(CORE_K_IMPORT, 1, CORE_RES_OK, 0), CORE_STAGE, BA, 300);
    jb_add(x, j_intent(CORE_K_START, 3), CORE_START, BA, 400);
    jb_add(x, j_intent(CORE_K_ROUTE_SWITCH, 4), CORE_PROMOTE, BA, 500);
    jb_add(x, j_done(CORE_K_ROUTE_SWITCH, 4, CORE_RES_OK, 0), CORE_WATCH, BA, 600);
    j = jr(CORE_J_DECISION, CORE_D_ROLLBACK);
    j.reason = CORE_R_EVIDENCE_FAIL;
    j.what_cls = CORE_WHAT_SIG;
    j.what = CORE_SIG_ALIVE;
    jb_add(x, j, CORE_ROLLBACK, BA, 700);
    if (with_start_done)
        jb_add(x, j_done(CORE_K_START, 3, CORE_RES_OK, 0), CORE_ROLLBACK, BA, 800);
}
static void J28_pos_recovery_input_fields(void)
{
    j_recovery_t v;
    rec_journal(&XJ, 0);
    CK(XJ.ok && j_recovery_input(XJ.b, XJ.len, BB, &v) == J_OK);
    CK(v.status == J_ST_CLEAN && v.valid_len == XJ.len && v.tail_len == 0 && v.nrec == XJ.n);
    CK(v.has_header && v.hdr.policy_mode == CORE_POLICY_READINESS_ONLY && v.hdr.nfn == 1 &&
       v.hdr.config_digest == UINT64_C(0x1122334455667788));
    CK(v.has_tx && v.txid == 7 && v.last_state == CORE_ROLLBACK && v.last_rec == 6);
    CK(v.intent_mask == ((1u << CORE_K_IMPORT) | (1u << CORE_K_START) | (1u << CORE_K_ROUTE_SWITCH)));
    CK(v.n_open == 1 && !v.open_overflow && v.open[0].kind == CORE_K_START && v.open[0].aid == 3);
    CK(v.max_aid == 4 && v.route_switch_ok && v.has_rollback && v.rollback_reason == CORE_R_EVIDENCE_FAIL);
    CK(!v.has_terminal && v.has_last && v.last_ts == 700 && memcmp(v.last_boot, BA, 16) == 0 && v.cross_boot);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && !v.cross_boot);
}
static void J28_neg_tail_and_earlier_tx_not_counted(void)
{
    j_recovery_t v;
    core_jrec_t j;
    rec_journal(&XJ, 1); /* the DONE start is torn: start stays open */
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len - 5, BA, &v) == J_OK);
    CK(v.status == J_ST_TORN && v.tail_len == XJ.off[XJ.n] - 5 - XJ.off[XJ.n - 1] && v.n_open == 1 &&
       v.open[0].kind == CORE_K_START && v.last_ts == 700);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && v.n_open == 0); /* complete: closed */
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 0); /* transaction 6 open, then transaction 7 */
    XJ.txid = 6;
    jb_add(&XJ, j_intent(CORE_K_ROUTE_SWITCH, 2), CORE_PROMOTE, BA, 1);
    XJ.txid = 7;
    XJ.next_rec = 1;
    j = jr(CORE_J_DECISION, CORE_D_UPDATE_REQUEST);
    jb_add(&XJ, j, CORE_CHECK, BA, 2);
    CK(XJ.ok && j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK);
    CK(v.txid == 7 && v.n_open == 0 && v.intent_mask == 0 && v.max_aid == 0 && !v.route_switch_ok);
    CK(j_recovery_input(XJ.b, 0, BA, &v) == J_OK && v.status == J_ST_EMPTY && !v.has_header && !v.has_tx &&
       !v.has_last && !v.cross_boot);
    CK(j_recovery_input(XJ.b + J_HDR_LEN, XJ.len - J_HDR_LEN, BA, &v) == J_OK && v.status == J_ST_NO_HEADER &&
       !v.has_tx && v.nrec == 0);
    CK(j_recovery_input(XJ.b, XJ.len, BA, NULL) == J_E_ARG && j_recovery_input(XJ.b, XJ.len, NULL, &v) == J_E_ARG);
}

/* C-16 (Q-57 (b), SPEC §12.8 RV-1): the rollback-kind DONEs after the LAST DECISION rollback, last one of each kind */
static void rb_decision(jb_t *x, uint32_t reason, int64_t ts)
{
    core_jrec_t j = jr(CORE_J_DECISION, CORE_D_ROLLBACK);
    j.reason = reason;
    jb_add(x, j, CORE_ROLLBACK, BA, ts);
}
static void J28_pos_rollback_dones_after_last_decision(void)
{
    j_recovery_t v;
    rec_journal(&XJ, 0); /* ... DECISION rollback evidence_fail (rec 6) */
    jb_add(&XJ, j_done(CORE_K_ROUTE_RESTORE, 6, CORE_RES_FAILED, CORE_CAUSE_ERROR), CORE_ROLLBACK, BA, 800);
    jb_add(&XJ, j_done(CORE_K_STOP_GRACEFUL, 7, CORE_RES_TIMEOUT, CORE_CAUSE_TIMEOUT), CORE_ROLLBACK, BA, 810);
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK);
    CK(v.rb_route_restore.present == 1 && v.rb_route_restore.result == CORE_RES_FAILED &&
       v.rb_route_restore.cause == CORE_CAUSE_ERROR);
    CK(v.rb_stop_graceful.present == 1 && v.rb_stop_graceful.result == CORE_RES_TIMEOUT &&
       v.rb_stop_graceful.cause == CORE_CAUSE_TIMEOUT && v.rb_stop_forced.present == 0);
    /* a crash, then the first recovery: NOTE recovery, DECISION rollback recovery, its own DONEs */
    jb_add(&XJ, j_note(CORE_N_RECOVERY, 8), CORE_IDLE, BA, 900);
    rb_decision(&XJ, CORE_R_RECOVERY, 910);
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && v.rollback_reason == CORE_R_RECOVERY);
    CK(v.rb_route_restore.present == 0 && v.rb_stop_graceful.present == 0 && v.rb_stop_forced.present == 0);
    jb_add(&XJ, j_done(CORE_K_CONTAIN, 9, CORE_RES_OK, 0), CORE_ROLLBACK, BA, 920); /* contain: not an input */
    jb_add(&XJ, j_done(CORE_K_STOP_GRACEFUL, 11, CORE_RES_FAILED, CORE_CAUSE_MISMATCH), CORE_ROLLBACK, BA, 930);
    jb_add(&XJ, j_done(CORE_K_STOP_FORCED, 12, CORE_RES_OK, 0), CORE_ROLLBACK, BA, 940);
    jb_add(&XJ, j_done(CORE_K_ROUTE_RESTORE, 10, CORE_RES_OK, 0), CORE_ROLLBACK, BA, 950);
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK);
    CK(v.rb_route_restore.present == 1 && v.rb_route_restore.result == CORE_RES_OK &&
       v.rb_route_restore.cause == CORE_CAUSE_NONE);
    CK(v.rb_stop_graceful.present == 1 && v.rb_stop_graceful.result == CORE_RES_FAILED &&
       v.rb_stop_graceful.cause == CORE_CAUSE_MISMATCH);
    CK(v.rb_stop_forced.present == 1 && v.rb_stop_forced.result == CORE_RES_OK && v.max_aid == 12);
    /* a second recovery's resumed DONE of the same kind: the last one counts */
    jb_add(&XJ, j_done(CORE_K_STOP_FORCED, 13, CORE_RES_TIMEOUT, CORE_CAUSE_TIMEOUT), CORE_ROLLBACK, BA, 960);
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && v.rb_stop_forced.result == CORE_RES_TIMEOUT &&
       v.rb_stop_forced.cause == CORE_CAUSE_TIMEOUT);
}
static void J28_neg_rollback_dones_reset_by_decision_tx_and_tail(void)
{
    j_recovery_t v;
    core_jrec_t j;
    rec_journal(&XJ, 0);
    jb_add(&XJ, j_done(CORE_K_ROUTE_RESTORE, 6, CORE_RES_OK, 0), CORE_ROLLBACK, BA, 800);
    jb_add(&XJ, j_done(CORE_K_STOP_FORCED, 7, CORE_RES_OK, 0), CORE_ROLLBACK, BA, 810);
    NEED(XJ.ok);
    /* the last DONE is torn: not reported */
    CK(j_recovery_input(XJ.b, XJ.len - 5, BA, &v) == J_OK && v.status == J_ST_TORN && v.rb_route_restore.present &&
       !v.rb_stop_forced.present);
    /* a later DECISION rollback clears the DONEs before it */
    rb_decision(&XJ, CORE_R_RECOVERY, 900);
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && !v.rb_route_restore.present && !v.rb_stop_forced.present);
    /* DONEs before any DECISION rollback (forward DONEs of the same aid space) are not rollback DONEs */
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 0);
    jb_add(&XJ, j_done(CORE_K_ROUTE_RESTORE, 1, CORE_RES_OK, 0), CORE_ROLLBACK, BA, 1);
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && v.has_tx && !v.has_rollback && !v.rb_route_restore.present);
    /* a new transaction resets them */
    rec_journal(&XJ, 0);
    jb_add(&XJ, j_done(CORE_K_STOP_GRACEFUL, 6, CORE_RES_OK, 0), CORE_ROLLBACK, BA, 800);
    XJ.txid = 8;
    XJ.next_rec = 1;
    j = jr(CORE_J_DECISION, CORE_D_UPDATE_REQUEST);
    jb_add(&XJ, j, CORE_CHECK, BA, 900);
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && v.txid == 8 && !v.rb_stop_graceful.present &&
       !v.has_rollback);
    CK(j_recovery_input(XJ.b, 0, BA, &v) == J_OK && !v.rb_route_restore.present && !v.rb_stop_graceful.present &&
       !v.rb_stop_forced.present);
}

/* ================= J-29 the Q-39 default (simulator only) ================= */
static void J29_pos_q39_restores_prev_and_stops_candidate(void)
{
    j_recovery_t v;
    j_q39_t q;
    rec_journal(&XJ, 0);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && j_q39_default(&v, &q) == J_OK);
    CK(q.act && q.restore && q.stop && q.next_aid == 5);
    v.intent_mask = 1u << CORE_K_START; /* no route_switch INTENT: stop only */
    CK(j_q39_default(&v, &q) == J_OK && q.act && !q.restore && q.stop && q.next_aid == 5);
}
static void J29_neg_q39_no_action_when_terminal_or_no_tx(void)
{
    j_recovery_t v;
    j_q39_t q;
    NEED(sample()); /* terminal record present */
    CK(j_recovery_input(SJ.b, SJ.len, BA, &v) == J_OK && v.has_terminal && v.terminal_name == CORE_D_TERMINAL);
    CK(j_q39_default(&v, &q) == J_OK && !q.act && !q.restore && !q.stop);
    CK(j_recovery_input(SJ.b, 0, BA, &v) == J_OK && j_q39_default(&v, &q) == J_OK && !q.act);
    rec_journal(&XJ, 0); /* import / stage INTENTs only: Q-39 names no action for them */
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.off[3], BA, &v) == J_OK && v.intent_mask == 1u << CORE_K_IMPORT);
    CK(j_q39_default(&v, &q) == J_OK && !q.act);
    CK(j_q39_default(NULL, &q) == J_E_ARG && j_q39_default(&v, NULL) == J_E_ARG);
}

/* ================= Task 9 coverage (docs/COVERAGE_CLASSIFICATION.md): writer refusals, open list, aid space ===== */
static int wr_same(const j_writer_t *a, const j_writer_t *b)
{
    return a->started == b->started && a->nfn == b->nfn && a->next_seq == b->next_seq && a->prev_crc == b->prev_crc &&
           a->last_txid == b->last_txid && a->last_rec == b->last_rec && a->nrec == b->nrec &&
           a->last_ts == b->last_ts && memcmp(a->last_boot, b->last_boot, J_BOOT_ID_LEN) == 0;
}
static j_header_t hdr1(void)
{
    j_header_t h;
    memset(&h, 0, sizeof h);
    h.policy_mode = CORE_POLICY_FULL;
    h.nfn = 1;
    h.config_digest = UINT64_C(0x1122334455667788);
    return h;
}
/* J-6 on the writer side: an entry before the header is refused, nothing written, the writer unchanged */
static void J6_neg_writer_refuses_entry_before_header(void)
{
    j_writer_t w, keep;
    uint8_t out[256];
    size_t n = 7;
    core_jrec_t j = j_intent(CORE_K_IMPORT, 1);
    j.txid = 7;
    j.rec = 1;
    j_writer_init(&w);
    keep = w;
    CK(j_writer_entry(&w, &j, CORE_IMPORT, BA, 10, out, sizeof out, &n) == J_E_NO_HEADER && n == 0);
    CK(wr_same(&w, &keep));
}
/* J-7 on the writer side: a second header is refused, nothing written, the writer unchanged */
static void J7_neg_writer_refuses_second_header(void)
{
    j_header_t h = hdr1();
    j_writer_t keep;
    uint8_t out[256];
    size_t n = 7;
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 100);
    NEED(XJ.ok);
    keep = XJ.w;
    CK(j_writer_header(&XJ.w, &h, BA, 200, out, sizeof out, &n) == J_E_DUP_HEADER && n == 0);
    CK(wr_same(&XJ.w, &keep));
}
/* J-15 on the writer side: after 2^32 - 1 entries the sequence number would repeat; the writer refuses */
static void J15_neg_writer_refuses_seq_wrap(void)
{
    core_jrec_t j = j_done(CORE_K_IMPORT, 1, CORE_RES_OK, 0);
    j_writer_t keep;
    uint8_t out[256];
    size_t n = 7;
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 100);
    NEED(XJ.ok);
    XJ.w.next_seq = 0xFFFFFFFFu; /* the public writer state after 2^32 - 2 entries */
    jb_add(&XJ, j_intent(CORE_K_IMPORT, 1), CORE_IMPORT, BA, 200);
    NEED(XJ.ok);
    CK(XJ.w.next_seq == 0u);
    j.txid = 7;
    j.rec = 2;
    keep = XJ.w;
    CK(j_writer_entry(&XJ.w, &j, CORE_STAGE, BA, 300, out, sizeof out, &n) == J_E_SEQ && n == 0);
    CK(wr_same(&XJ.w, &keep));
}
/* J-25: NULL arguments and encoder refusals pass through the writer; nothing written, the writer unchanged */
static void J25_neg_null_arguments_and_encoder_refusals(void)
{
    j_header_t h = hdr1();
    j_writer_t w, keep;
    uint8_t out[256];
    size_t n = 7;
    uint32_t c = 0, seq;
    core_jrec_t j = j_intent(CORE_K_IMPORT, 1);
    j.txid = 7;
    j.rec = 1;
    CK(j_encode_header(NULL, BA, 0, out, sizeof out, &n, &c) == J_E_ARG && n == 0);
    CK(j_encode_header(&h, NULL, 0, out, sizeof out, &n, &c) == J_E_ARG);
    CK(j_encode_header(&h, BA, 0, NULL, sizeof out, &n, &c) == J_E_ARG);
    CK(j_encode_header(&h, BA, 0, out, sizeof out, NULL, &c) == J_E_ARG);
    n = 7;
    CK(j_encode_entry(&j, CORE_IMPORT, CORE_FN_MAX + 1u, 1, 0, BA, 0, out, sizeof out, &n, &c) == J_E_HEADER && n == 0);
    j_writer_init(&w);
    n = 7;
    CK(j_writer_header(NULL, &h, BA, 0, out, sizeof out, &n) == J_E_ARG && n == 0);
    keep = w;
    CK(j_writer_header(&w, &h, BA, -1, out, sizeof out, &n) == J_E_TS && n == 0 && wr_same(&w, &keep));
    CK(j_writer_header(&w, &h, BA, 0, out, sizeof out, &n) == J_OK && n == J_HDR_LEN && w.started);
    CK(j_writer_entry(NULL, &j, CORE_IMPORT, BA, 10, out, sizeof out, &n) == J_E_ARG && n == 0);
    CK(j_writer_entry(&w, NULL, CORE_IMPORT, BA, 10, out, sizeof out, &n) == J_E_ARG);
    CK(j_writer_entry(&w, &j, CORE_IMPORT, NULL, 10, out, sizeof out, &n) == J_E_ARG);
    keep = w;
    seq = w.next_seq;
    CK(j_writer_entry(&w, &j, CORE_IMPORT, BA, 10, out, 8, &n) == J_E_CAP && n == 0 && wr_same(&w, &keep));
    CK(j_writer_entry(&w, &j, CORE_IMPORT, BA, 10, out, sizeof out, &n) == J_OK && n >= J_REC_MIN &&
       w.next_seq == seq + 1u);
    j_reader_init(NULL, out, n); /* no reader: nothing written, no fault */
}
/* J-28: a DONE closes its own INTENT wherever it is in the open list; more than J_OPEN_MAX open sets the flag */
static void J28_pos_open_list_closes_any_entry_and_reports_overflow(void)
{
    j_recovery_t v;
    uint32_t k;
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 100);
    jb_add(&XJ, j_intent(CORE_K_IMPORT, 1), CORE_IMPORT, BA, 200);
    jb_add(&XJ, j_intent(CORE_K_STAGE, 2), CORE_STAGE, BA, 300);
    jb_add(&XJ, j_done(CORE_K_IMPORT, 1, CORE_RES_OK, 0), CORE_STAGE, BA, 400); /* closes the first entry */
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && v.n_open == 1 && !v.open_overflow);
    CK(v.open[0].kind == CORE_K_STAGE && v.open[0].aid == 2);
    for (k = 0; k < J_OPEN_MAX; k++)
        jb_add(&XJ, j_intent(CORE_K_START, 10 + k), CORE_START, BA, 500 + k);
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && v.n_open == J_OPEN_MAX && v.open_overflow == 1);
    CK(v.open[0].kind == CORE_K_STAGE && v.open[J_OPEN_MAX - 1].aid == 10 + J_OPEN_MAX - 2);
}
static void J28_neg_exactly_j_open_max_open_no_overflow(void)
{
    j_recovery_t v;
    uint32_t k;
    jb_hdr(&XJ, CORE_POLICY_FULL, 1, BA, 100);
    for (k = 0; k < J_OPEN_MAX; k++)
        jb_add(&XJ, j_intent(CORE_K_START, 10 + k), CORE_START, BA, 500 + k);
    NEED(XJ.ok);
    CK(j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK && v.n_open == J_OPEN_MAX && v.open_overflow == 0);
}
/* J-29: no aid is left for a new action when the journal already used 0xFFFFFFFF */
static void J29_neg_q39_no_aid_left(void)
{
    j_recovery_t v;
    j_q39_t q;
    rec_journal(&XJ, 0);
    NEED(XJ.ok && j_recovery_input(XJ.b, XJ.len, BA, &v) == J_OK);
    v.max_aid = 0xFFFFFFFFu;
    CK(j_q39_default(&v, &q) == J_E_ENUM && !q.act && !q.restore && !q.stop);
}

/* ================= extra: every slot layout round-trips; names complete ================= */
static void round_trip_every_layout(void)
{
    uint32_t t, nm, nfn;
    int bad = 0, cnt = 0;
    static const uint32_t names[5] = {CORE_K_REMOVE_PREVIOUS + 1, CORE_K_COUNT, CORE_D_TERMINAL + 1,
                                      CORE_H_ROUTE_SWITCH_FAILED + 1, CORE_N_COUNT};
    for (nfn = 0; nfn <= CORE_FN_MAX; nfn++) {
        jb_hdr(&XJ, CORE_POLICY_FULL, nfn, BA, 0);
        for (t = 0; t < 5; t++)
            for (nm = 0; nm < names[t]; nm++) {
                core_jrec_t j = jr(t, nm);
                uint32_t i;
                j.aid = 1000 + nm;
                if (t == CORE_J_DECISION) {
                    j.aid = 0;
                    if (nm == CORE_D_UPDATE_REQUEST || nm == CORE_D_CHECK_PASSED) {
                        j.u1 = 1;
                        j.u2 = 2;
                        j.u3 = nm == CORE_D_UPDATE_REQUEST ? 3 : 0;
                    }
                    if (nm == CORE_D_PROMOTE) {
                        j.nfn = nfn;
                        j.dur_us = 77;
                        for (i = 0; i < nfn; i++) {
                            j.win[i][0] = i;
                            j.win[i][1] = 10 + i;
                            j.win[i][2] = 100 + i;
                        }
                    }
                    if (nm == CORE_D_TERMINAL)
                        j.outcome = CORE_ATTENTION;
                } else if (t == CORE_J_HOLD || t == CORE_J_NOTE) {
                    j.aid = 0;
                    j.ref = t == CORE_J_NOTE ? 4242 : 0;
                }
                jb_add(&XJ, j, CORE_IDLE, BA, (int64_t)XJ.n);
                cnt++;
            }
        if (!XJ.ok || walk(XJ.b, XJ.len) != XJ.n || R.status != J_ST_CLEAN)
            bad++;
        for (t = 1; t < XJ.n && t < R.nrec; t++)
            bad += !jrec_eq(&RR[t].j, &XJ.j[t]);
    }
    printf("    %d records in %u journals\n", cnt, CORE_FN_MAX + 1);
    CK(bad == 0);
}
static void names_complete(void)
{
    int i;
    for (i = 0; i < J_E_COUNT; i++)
        CK(strcmp(j_err_name(i), "?") != 0);
    for (i = 0; i < J_ST_COUNT; i++)
        CK(strcmp(j_status_name(i), "?") != 0);
    CK(strcmp(j_err_name(J_E_COUNT), "?") == 0 && strcmp(j_status_name(-1), "?") == 0);
    CK(strcmp(j_err_name(J_E_CHAIN), "chain") == 0 && strcmp(j_status_name(J_ST_TORN), "TORN") == 0);
}

static const th_case_t cases[] = {
    {"J1_pos_little_endian_layout", J1_pos_little_endian_layout},
    {"J1_neg_big_endian_fields_refused", J1_neg_big_endian_fields_refused},
    {"J2_pos_records_back_to_back", J2_pos_records_back_to_back},
    {"J2_neg_byte_between_records", J2_neg_byte_between_records},
    {"J3_pos_magic_version_kind", J3_pos_magic_version_kind},
    {"J3_neg_bad_magic_fmt_kind", J3_neg_bad_magic_fmt_kind},
    {"J4_pos_min_and_max_length", J4_pos_min_and_max_length},
    {"J4_neg_length_out_of_bounds_or_inconsistent", J4_neg_length_out_of_bounds_or_inconsistent},
    {"J5_pos_time_range_bounds", J5_pos_time_range_bounds},
    {"J5_neg_time_out_of_range", J5_neg_time_out_of_range},
    {"J6_pos_header_first_fields", J6_pos_header_first_fields},
    {"J6_neg_headerless", J6_neg_headerless},
    {"J7_pos_single_header", J7_pos_single_header},
    {"J7_neg_second_header", J7_neg_second_header},
    {"J8_pos_policy_in_header", J8_pos_policy_in_header},
    {"J8_neg_policy_or_nfn_out_of_range", J8_neg_policy_or_nfn_out_of_range},
    {"J9_pos_slot_counts", J9_pos_slot_counts},
    {"J9_neg_slot_count_mismatch", J9_neg_slot_count_mismatch},
    {"J10_pos_enum_boundaries", J10_pos_enum_boundaries},
    {"J10_neg_enum_out_of_range", J10_neg_enum_out_of_range},
    {"J11_pos_name_equals_kind", J11_pos_name_equals_kind},
    {"J11_neg_name_differs_from_kind", J11_neg_name_differs_from_kind},
    {"J12_pos_crc32c_check_value", J12_pos_crc32c_check_value},
    {"J12_neg_crc_mismatch_refused", J12_neg_crc_mismatch_refused},
    {"J13_pos_chain_links", J13_pos_chain_links},
    {"J13_neg_chain_break_every_position", J13_neg_chain_break_every_position},
    {"J14_pos_config_digest_known_answers", J14_pos_config_digest_known_answers},
    {"J14_neg_every_field_changes_digest", J14_neg_every_field_changes_digest},
    {"J15_pos_seq_strictly_increasing", J15_pos_seq_strictly_increasing},
    {"J15_neg_seq_gap_repeat_decrease", J15_neg_seq_gap_repeat_decrease},
    {"J16_pos_txid_non_decreasing", J16_pos_txid_non_decreasing},
    {"J16_neg_txid_decrease_or_zero", J16_neg_txid_decrease_or_zero},
    {"J17_pos_rec_contiguous_within_txid", J17_pos_rec_contiguous_within_txid},
    {"J17_neg_rec_gap_repeat_decrease", J17_neg_rec_gap_repeat_decrease},
    {"J18_pos_time_order", J18_pos_time_order},
    {"J18_neg_time_decrease_same_boot", J18_neg_time_decrease_same_boot},
    {"J19_pos_bounded_work_exact_buffer", J19_pos_bounded_work_exact_buffer},
    {"J19_neg_work_stops_at_first_bad_record", J19_neg_work_stops_at_first_bad_record},
    {"J20_pos_trusted_prefix_and_tail", J20_pos_trusted_prefix_and_tail},
    {"J20_neg_valid_records_after_bad_one_not_returned", J20_neg_valid_records_after_bad_one_not_returned},
    {"J21_pos_clean_empty_torn", J21_pos_clean_empty_torn},
    {"J21_neg_corrupt_is_not_torn", J21_neg_corrupt_is_not_torn},
    {"J22_pos_truncation_every_offset", J22_pos_truncation_every_offset},
    {"J22_neg_bit_flip_every_bit", J22_neg_bit_flip_every_bit},
    {"J23_pos_iterator_in_order", J23_pos_iterator_in_order},
    {"J23_neg_null_arguments", J23_neg_null_arguments},
    {"J24_pos_append_after_truncating_tail", J24_pos_append_after_truncating_tail},
    {"J24_neg_append_behind_torn_tail_hidden", J24_neg_append_behind_torn_tail_hidden},
    {"J25_pos_real_core_output_round_trip", J25_pos_real_core_output_round_trip},
    {"J25_neg_invalid_record_refused_nothing_written", J25_neg_invalid_record_refused_nothing_written},
    {"J26_pos_jd_only_after_fsync", J26_pos_jd_only_after_fsync},
    {"J26_neg_no_jd_without_fsync_or_after_failure", J26_neg_no_jd_without_fsync_or_after_failure},
    {"J27_pos_jd_carries_core_rec", J27_pos_jd_carries_core_rec},
    {"J27_neg_rec_zero_or_not_increasing_refused", J27_neg_rec_zero_or_not_increasing_refused},
    {"J28_pos_recovery_input_fields", J28_pos_recovery_input_fields},
    {"J28_neg_tail_and_earlier_tx_not_counted", J28_neg_tail_and_earlier_tx_not_counted},
    {"J28_pos_rollback_dones_after_last_decision", J28_pos_rollback_dones_after_last_decision},
    {"J28_neg_rollback_dones_reset_by_decision_tx_and_tail", J28_neg_rollback_dones_reset_by_decision_tx_and_tail},
    {"J29_pos_q39_restores_prev_and_stops_candidate", J29_pos_q39_restores_prev_and_stops_candidate},
    {"J29_neg_q39_no_action_when_terminal_or_no_tx", J29_neg_q39_no_action_when_terminal_or_no_tx},
    {"round_trip_every_layout", round_trip_every_layout},
    {"names_complete", names_complete},
    {"J6_neg_writer_refuses_entry_before_header", J6_neg_writer_refuses_entry_before_header},
    {"J7_neg_writer_refuses_second_header", J7_neg_writer_refuses_second_header},
    {"J15_neg_writer_refuses_seq_wrap", J15_neg_writer_refuses_seq_wrap},
    {"J25_neg_null_arguments_and_encoder_refusals", J25_neg_null_arguments_and_encoder_refusals},
    {"J28_pos_open_list_closes_any_entry_and_reports_overflow", J28_pos_open_list_closes_any_entry_and_reports_overflow},
    {"J28_neg_exactly_j_open_max_open_no_overflow", J28_neg_exactly_j_open_max_open_no_overflow},
    {"J29_neg_q39_no_aid_left", J29_neg_q39_no_aid_left},
};

int main(void) { return th_run("test_journal", cases, sizeof cases / sizeof cases[0]); }
