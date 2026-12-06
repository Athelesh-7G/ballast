/* parse/src/journal.c: journal codec, reader, durability gate, recovery input and the Q-39 default (B2 Task 5).
 * Specification: docs/JOURNAL_FORMAT.md, rules J-1 … J-29 ("J-n" below). Pure C11 (J-19): no allocation, I/O,
 * clock, global or static mutable state, floating point or library call; every byte is read through rd*() from a
 * caller buffer, inside the length the caller gave. */
#include "ballast_journal.h"

static const uint8_t MAGIC[4] = {0x42u, 0x4Cu, 0x53u, 0x4Au}; /* "BLSJ" (J-3) */
#define SLOTS_MAX 14u                                          /* promote with 4 functions (J-4) */

/* ---- little-endian, byte by byte (J-1) ---- */
static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32); }
static void wr16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}
static void wr32(uint8_t *p, uint32_t v)
{
    wr16(p, v & 0xFFFFu);
    wr16(p + 2, v >> 16);
}
static void wr64(uint8_t *p, uint64_t v)
{
    wr32(p, (uint32_t)(v & 0xFFFFFFFFu));
    wr32(p + 4, (uint32_t)(v >> 32));
}
/* two's complement (J-1) without implementation-defined conversion */
static int64_t s64(uint64_t u) { return u <= (uint64_t)INT64_MAX ? (int64_t)u : -(int64_t)(~u) - 1; }
static uint64_t u64(int64_t v) { return (uint64_t)v; }
static int same_boot(const uint8_t *a, const uint8_t *b)
{
    uint32_t i;
    for (i = 0; i < J_BOOT_ID_LEN; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}
static void copy_boot(uint8_t *dst, const uint8_t *src)
{
    uint32_t i;
    for (i = 0; i < J_BOOT_ID_LEN; i++)
        dst[i] = src[i];
}

/* ---- CRC-32C, bitwise (J-12) ---- */
uint32_t j_crc32c(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    int k;
    if (!p)
        return 0u;
    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++)
            c = (c >> 1) ^ (0x82F63B78u & (0u - (c & 1u)));
    }
    return c ^ 0xFFFFFFFFu;
}

/* ---- FNV-1a 64 and the configuration digest (J-14) ---- */
uint64_t j_fnv1a64(uint64_t h, const uint8_t *p, size_t n)
{
    size_t i;
    if (!p)
        return h;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= UINT64_C(0x100000001b3);
    }
    return h;
}
static uint64_t fnv_u32(uint64_t h, uint32_t v)
{
    uint8_t b[4];
    wr32(b, v);
    return j_fnv1a64(h, b, 4);
}
uint64_t j_config_digest(const core_config_t *cfg, const core_profile_t *prof, uint32_t nfn)
{
    uint64_t h = J_FNV_BASIS;
    uint32_t i;
    if (!cfg || nfn > CORE_FN_MAX || (nfn && !prof))
        return 0u;
    /* core_config_t in declaration order (16 fields) */
    h = fnv_u32(h, cfg->journal_timeout_ms);
    h = fnv_u32(h, cfg->check_timeout_ms);
    h = fnv_u32(h, cfg->import_timeout_ms);
    h = fnv_u32(h, cfg->stage_timeout_ms);
    h = fnv_u32(h, cfg->start_timeout_ms);
    h = fnv_u32(h, cfg->route_switch_timeout_ms);
    h = fnv_u32(h, cfg->remove_timeout_ms);
    h = fnv_u32(h, cfg->contain_timeout_ms);
    h = fnv_u32(h, cfg->route_restore_timeout_ms);
    h = fnv_u32(h, cfg->stop_grace_ms);
    h = fnv_u32(h, cfg->stop_forced_timeout_ms);
    h = fnv_u32(h, cfg->ready_max_age_ms);
    h = fnv_u32(h, cfg->ignored_note_cap);
    h = fnv_u32(h, cfg->act_cap);
    h = fnv_u32(h, cfg->mode_max_age_ms);
    h = fnv_u32(h, cfg->policy_mode);
    h = fnv_u32(h, nfn);
    for (i = 0; i < nfn; i++) { /* core_profile_t in declaration order (13 fields) */
        const core_profile_t *p = &prof[i];
        h = fnv_u32(h, p->cpu);
        h = fnv_u32(h, p->period_us);
        h = fnv_u32(h, p->deadline_us);
        h = fnv_u32(h, p->warn_us);
        h = fnv_u32(h, p->safety_relevant);
        h = fnv_u32(h, p->window_ms);
        h = fnv_u32(h, p->budget_samples);
        h = fnv_u32(h, p->max_misses);
        h = fnv_u32(h, p->has_warn_budget);
        h = fnv_u32(h, p->max_warnings);
        h = fnv_u32(h, p->max_age_ms);
        h = fnv_u32(h, p->unknown_reaction_ms);
        h = fnv_u32(h, p->allowed_cpu_mask);
    }
    return h;
}

/* ---- slot table (§5, J-9) ---- */
uint32_t j_nslots(uint32_t type, uint32_t name, uint32_t nfn)
{
    if (nfn > CORE_FN_MAX)
        return 0u;
    switch (type) {
    case CORE_J_INTENT: return name <= CORE_K_REMOVE_PREVIOUS ? 2u : 0u;
    case CORE_J_DONE: return name < CORE_K_COUNT ? 4u : 0u;
    case CORE_J_DECISION:
        switch (name) {
        case CORE_D_UPDATE_REQUEST: return 3u;
        case CORE_D_CHECK_PASSED: return 2u;
        case CORE_D_REJECT: return 3u;
        case CORE_D_PROMOTE: return 2u + 3u * nfn;
        case CORE_D_ROLLBACK: return 10u;
        case CORE_D_COMMIT: return 4u;
        case CORE_D_TERMINAL: return 9u;
        default: return 0u;
        }
    case CORE_J_HOLD: return name <= CORE_H_ROUTE_SWITCH_FAILED ? 4u : 0u;
    case CORE_J_NOTE: return name < CORE_N_COUNT ? 1u : 0u;
    default: return 0u;
    }
}

/* ---- slot values (J-10, J-11) ---- */
static int in_u32(int64_t v) { return v >= 0 && v <= (int64_t)0xFFFFFFFFu; }
static int in_0_to(int64_t v, uint32_t hi) { return v >= 0 && v <= (int64_t)hi; }
static int what_ok(int64_t cls, int64_t what)
{
    switch (cls) {
    case CORE_WHAT_NONE: return what == 0;
    case CORE_WHAT_SIG: return in_0_to(what, CORE_SIG_MODE);
    case CORE_WHAT_KIND: return in_0_to(what, CORE_K_COUNT - 1u);
    default: return 0;
    }
}
static int fn_ok(int64_t fn, uint32_t nfn) { return fn == (int64_t)CORE_NONE || (fn >= 0 && fn < (int64_t)nfn); }

static int chk_slots(uint32_t type, uint32_t name, const int64_t *s, uint32_t nfn)
{
    uint32_t i;
    int ok = 1;
    switch (type) {
    case CORE_J_INTENT:
    case CORE_J_DONE:
        if (s[0] != (int64_t)name)
            return J_E_NAME; /* J-11 */
        ok = in_u32(s[1]);
        if (type == CORE_J_DONE)
            ok = ok && in_0_to(s[2], CORE_RES_UNAVAILABLE) && in_0_to(s[3], CORE_CAUSE_TIMEOUT);
        break;
    case CORE_J_DECISION:
        switch (name) {
        case CORE_D_UPDATE_REQUEST: ok = in_u32(s[0]) && in_u32(s[1]) && in_u32(s[2]); break;
        case CORE_D_CHECK_PASSED: ok = in_u32(s[0]) && in_u32(s[1]); break;
        case CORE_D_REJECT: ok = in_0_to(s[0], CORE_R_COUNT - 1u) && s[1] >= 0 && s[2] >= 0; break;
        case CORE_D_PROMOTE:
            if (s[1] != (int64_t)nfn)
                return J_E_NSLOTS; /* J-9 */
            for (i = 0; i < 3u * nfn; i++)
                ok = ok && in_u32(s[2 + i]);
            break;
        case CORE_D_ROLLBACK:
            ok = in_0_to(s[0], CORE_R_COUNT - 1u) && what_ok(s[1], s[2]) && fn_ok(s[3], nfn) &&
                 in_0_to(s[7], CORE_CT_TIMEOUT) && in_0_to(s[8], CORE_RT_TIMEOUT) && in_0_to(s[9], CORE_SP_TIMEOUT);
            break;
        case CORE_D_COMMIT: ok = in_u32(s[1]) && s[2] >= 0 && s[3] >= 0; break;
        default: /* CORE_D_TERMINAL */
            ok = (s[0] == CORE_ROLLED_BACK || s[0] == CORE_ATTENTION) && in_0_to(s[1], CORE_CT_TIMEOUT) &&
                 in_0_to(s[2], CORE_RT_TIMEOUT) && in_0_to(s[3], CORE_SP_TIMEOUT) &&
                 in_0_to(s[4], CORE_CAUSE_TIMEOUT) && in_0_to(s[5], CORE_CAUSE_TIMEOUT) &&
                 in_0_to(s[6], CORE_LEFT_IMAGE | CORE_LEFT_CONTAINER) && s[7] >= 0 && s[8] >= 0;
            break;
        }
        break;
    case CORE_J_HOLD:
        ok = what_ok(s[0], s[1]) && fn_ok(s[2], nfn) && in_0_to(s[3], CORE_R_COUNT - 1u);
        break;
    default: /* CORE_J_NOTE */
        ok = in_u32(s[0]);
        break;
    }
    return ok ? J_OK : J_E_ENUM;
}

/* core_jrec_t → slots, in the §5 order; a counter above 2^63 − 1 cannot be represented (J-10) */
static int to_slots(const core_jrec_t *j, int64_t *s)
{
    uint32_t i, k;
    if (j->ignored > (uint64_t)INT64_MAX || j->suppressed > (uint64_t)INT64_MAX)
        if ((j->type == CORE_J_DECISION) &&
            (j->name == CORE_D_REJECT || j->name == CORE_D_COMMIT || j->name == CORE_D_TERMINAL))
            return J_E_ENUM;
    switch (j->type) {
    case CORE_J_INTENT:
        s[0] = j->kind;
        s[1] = j->aid;
        break;
    case CORE_J_DONE:
        s[0] = j->kind;
        s[1] = j->aid;
        s[2] = j->result;
        s[3] = j->cause;
        break;
    case CORE_J_DECISION:
        switch (j->name) {
        case CORE_D_UPDATE_REQUEST:
            s[0] = j->u1;
            s[1] = j->u2;
            s[2] = j->u3;
            break;
        case CORE_D_CHECK_PASSED:
            s[0] = j->u1;
            s[1] = j->u2;
            break;
        case CORE_D_REJECT:
            s[0] = j->reason;
            s[1] = (int64_t)j->ignored;
            s[2] = (int64_t)j->suppressed;
            break;
        case CORE_D_PROMOTE: /* j->nfn ≤ CORE_FN_MAX checked by the caller */
            s[0] = j->dur_us;
            s[1] = j->nfn;
            for (i = 0; i < j->nfn; i++)
                for (k = 0; k < 3u; k++)
                    s[2u + 3u * i + k] = j->win[i][k];
            break;
        case CORE_D_ROLLBACK:
            s[0] = j->reason;
            s[1] = j->what_cls;
            s[2] = j->what;
            s[3] = j->fn;
            s[4] = j->m1;
            s[5] = j->m2;
            s[6] = j->m3;
            s[7] = j->contain;
            s[8] = j->route;
            s[9] = j->stop;
            break;
        case CORE_D_COMMIT:
            s[0] = j->dur_us;
            s[1] = j->offcpu;
            s[2] = (int64_t)j->ignored;
            s[3] = (int64_t)j->suppressed;
            break;
        default: /* CORE_D_TERMINAL */
            s[0] = j->outcome;
            s[1] = j->contain;
            s[2] = j->route;
            s[3] = j->stop;
            s[4] = j->route_short;
            s[5] = j->stop_short;
            s[6] = j->left;
            s[7] = (int64_t)j->ignored;
            s[8] = (int64_t)j->suppressed;
            break;
        }
        break;
    case CORE_J_HOLD:
        s[0] = j->what_cls;
        s[1] = j->what;
        s[2] = j->fn;
        s[3] = j->reason;
        break;
    default: /* CORE_J_NOTE */
        s[0] = j->ref;
        break;
    }
    return J_OK;
}

/* slots (already range-checked) → core_jrec_t; members the record does not carry are 0, fn = CORE_NONE */
static void from_slots(uint32_t type, uint32_t name, const int64_t *s, core_jrec_t *j)
{
    uint32_t i, k;
    j->fn = CORE_NONE;
    switch (type) {
    case CORE_J_INTENT:
    case CORE_J_DONE:
        j->kind = (uint32_t)s[0];
        j->aid = (uint32_t)s[1];
        if (type == CORE_J_DONE) {
            j->result = (uint32_t)s[2];
            j->cause = (uint32_t)s[3];
        }
        break;
    case CORE_J_DECISION:
        switch (name) {
        case CORE_D_UPDATE_REQUEST:
            j->u1 = (uint32_t)s[0];
            j->u2 = (uint32_t)s[1];
            j->u3 = (uint32_t)s[2];
            break;
        case CORE_D_CHECK_PASSED:
            j->u1 = (uint32_t)s[0];
            j->u2 = (uint32_t)s[1];
            break;
        case CORE_D_REJECT:
            j->reason = (uint32_t)s[0];
            j->ignored = (uint64_t)s[1];
            j->suppressed = (uint64_t)s[2];
            break;
        case CORE_D_PROMOTE:
            j->dur_us = s[0];
            j->nfn = (uint32_t)s[1];
            for (i = 0; i < j->nfn && i < CORE_FN_MAX; i++)
                for (k = 0; k < 3u; k++)
                    j->win[i][k] = (uint32_t)s[2u + 3u * i + k];
            break;
        case CORE_D_ROLLBACK:
            j->reason = (uint32_t)s[0];
            j->what_cls = (uint32_t)s[1];
            j->what = (uint32_t)s[2];
            j->fn = (uint32_t)s[3];
            j->m1 = s[4];
            j->m2 = s[5];
            j->m3 = s[6];
            j->contain = (uint32_t)s[7];
            j->route = (uint32_t)s[8];
            j->stop = (uint32_t)s[9];
            break;
        case CORE_D_COMMIT:
            j->dur_us = s[0];
            j->offcpu = (uint32_t)s[1];
            j->ignored = (uint64_t)s[2];
            j->suppressed = (uint64_t)s[3];
            break;
        default: /* CORE_D_TERMINAL */
            j->outcome = (uint32_t)s[0];
            j->contain = (uint32_t)s[1];
            j->route = (uint32_t)s[2];
            j->stop = (uint32_t)s[3];
            j->route_short = (uint32_t)s[4];
            j->stop_short = (uint32_t)s[5];
            j->left = (uint32_t)s[6];
            j->ignored = (uint64_t)s[7];
            j->suppressed = (uint64_t)s[8];
            break;
        }
        break;
    case CORE_J_HOLD:
        j->what_cls = (uint32_t)s[0];
        j->what = (uint32_t)s[1];
        j->fn = (uint32_t)s[2];
        j->reason = (uint32_t)s[3];
        break;
    default: /* CORE_J_NOTE */
        j->ref = (uint32_t)s[0];
        break;
    }
}

/* ---- encoder (J-25) ---- */
static void put_fixed(uint8_t *b, uint32_t len, uint32_t kind, uint32_t seq, uint32_t prev_crc, const uint8_t *boot,
                      int64_t ts, uint32_t txid)
{
    uint32_t i;
    for (i = 0; i < 4u; i++)
        b[i] = MAGIC[i];
    wr16(b + 4, len);
    b[6] = (uint8_t)J_FMT;
    b[7] = (uint8_t)kind;
    wr32(b + 8, seq);
    wr32(b + 12, prev_crc);
    copy_boot(b + 16, boot);
    wr64(b + 32, u64(ts));
    wr32(b + 40, txid);
}
static int emit(const uint8_t *b, uint32_t len, uint8_t *out, size_t cap, size_t *outlen, uint32_t *crc_out)
{
    uint32_t i;
    if (cap < len)
        return J_E_CAP;
    for (i = 0; i < len; i++)
        out[i] = b[i];
    *outlen = len;
    if (crc_out)
        *crc_out = rd32(b + len - 4u);
    return J_OK;
}

int j_encode_header(const j_header_t *h, const uint8_t boot_id[J_BOOT_ID_LEN], int64_t ts_us, uint8_t *out,
                    size_t cap, size_t *len, uint32_t *crc)
{
    uint8_t b[J_HDR_LEN];
    if (len)
        *len = 0;
    if (!h || !boot_id || !out || !len)
        return J_E_ARG;
    if (ts_us < 0 || ts_us > J_TS_MAX)
        return J_E_TS;
    if (h->policy_mode > CORE_POLICY_READINESS_ONLY || h->nfn > CORE_FN_MAX)
        return J_E_HEADER;
    put_fixed(b, J_HDR_LEN, J_KIND_HEADER, 0u, 0u, boot_id, ts_us, 0u);
    wr32(b + 44, h->policy_mode);
    wr32(b + 48, h->nfn);
    wr64(b + 52, h->config_digest);
    wr32(b + 60, j_crc32c(b, 60));
    return emit(b, J_HDR_LEN, out, cap, len, crc);
}

int j_encode_entry(const core_jrec_t *j, uint32_t state, uint32_t nfn, uint32_t seq, uint32_t prev_crc,
                   const uint8_t boot_id[J_BOOT_ID_LEN], int64_t ts_us, uint8_t *out, size_t cap, size_t *len,
                   uint32_t *crc)
{
    uint8_t b[J_REC_MAX];
    int64_t s[SLOTS_MAX] = {0};
    uint32_t n, k, L;
    int e;
    if (len)
        *len = 0;
    if (!j || !boot_id || !out || !len)
        return J_E_ARG;
    if (nfn > CORE_FN_MAX)
        return J_E_HEADER;
    if (ts_us < 0 || ts_us > J_TS_MAX)
        return J_E_TS;
    if (j->txid == 0u)
        return J_E_TXID;
    if (j->rec == 0u)
        return J_E_REC;
    if (j->type > CORE_J_NOTE || state >= CORE_STATE_COUNT)
        return J_E_ENUM;
    n = j_nslots(j->type, j->name, nfn);
    if (n == 0u)
        return J_E_ENUM;
    if (j->type == CORE_J_DECISION && j->name == CORE_D_PROMOTE && j->nfn != nfn)
        return J_E_NSLOTS;
    e = to_slots(j, s);
    if (e == J_OK)
        e = chk_slots(j->type, j->name, s, nfn);
    if (e != J_OK)
        return e;
    L = 56u + 8u * n;
    put_fixed(b, L, J_KIND_ENTRY, seq, prev_crc, boot_id, ts_us, j->txid);
    wr32(b + 44, j->rec);
    b[48] = (uint8_t)j->type;
    b[49] = (uint8_t)j->name;
    b[50] = (uint8_t)state;
    b[51] = (uint8_t)n;
    for (k = 0; k < n; k++)
        wr64(b + 52u + 8u * k, u64(s[k]));
    wr32(b + L - 4u, j_crc32c(b, L - 4u));
    return emit(b, L, out, cap, len, crc);
}

/* ---- writer ---- */
void j_writer_init(j_writer_t *w)
{
    j_writer_t z = {0};
    if (w)
        *w = z;
}

int j_writer_header(j_writer_t *w, const j_header_t *h, const uint8_t boot_id[J_BOOT_ID_LEN], int64_t ts_us,
                    uint8_t *out, size_t cap, size_t *len)
{
    uint32_t c = 0;
    int e;
    if (len)
        *len = 0;
    if (!w)
        return J_E_ARG;
    if (w->started)
        return J_E_DUP_HEADER; /* J-7 */
    e = j_encode_header(h, boot_id, ts_us, out, cap, len, &c);
    if (e != J_OK)
        return e;
    w->started = 1;
    w->nfn = h->nfn;
    w->next_seq = 1;
    w->prev_crc = c;
    w->last_txid = 0;
    w->last_rec = 0;
    w->nrec = 1;
    copy_boot(w->last_boot, boot_id);
    w->last_ts = ts_us;
    return J_OK;
}

int j_writer_entry(j_writer_t *w, const core_jrec_t *j, uint32_t state, const uint8_t boot_id[J_BOOT_ID_LEN],
                   int64_t ts_us, uint8_t *out, size_t cap, size_t *len)
{
    uint32_t c = 0;
    int e;
    if (len)
        *len = 0;
    if (!w || !j || !boot_id)
        return J_E_ARG;
    if (!w->started)
        return J_E_NO_HEADER; /* J-6 */
    if (j->txid == 0u || j->txid < w->last_txid)
        return J_E_TXID; /* J-16 */
    if (j->txid == w->last_txid && j->rec != w->last_rec + 1u)
        return J_E_REC; /* J-17 */
    if (same_boot(boot_id, w->last_boot) && ts_us < w->last_ts)
        return J_E_TIME; /* J-18 */
    if (w->next_seq == 0u)
        return J_E_SEQ; /* J-15: 2^32 records; seq would repeat */
    e = j_encode_entry(j, state, w->nfn, w->next_seq, w->prev_crc, boot_id, ts_us, out, cap, len, &c);
    if (e != J_OK)
        return e;
    w->next_seq++;
    w->prev_crc = c;
    w->last_txid = j->txid;
    w->last_rec = j->rec;
    w->nrec++;
    copy_boot(w->last_boot, boot_id);
    w->last_ts = ts_us;
    return J_OK;
}

/* ---- reader (J-19 … J-23) ---- */
void j_reader_init(j_reader_t *r, const uint8_t *buf, size_t len)
{
    j_reader_t z = {0};
    if (!r)
        return;
    *r = z;
    r->buf = buf;
    r->len = len;
    r->status = J_ST_WALKING;
    r->err = J_OK;
}

static size_t min_sz(size_t a, size_t b) { return a < b ? a : b; }

/* Examine the record at p with `avail` bytes present (≥ 1). Each field is checked as soon as all of its bytes are
 * present, in byte order; slot values and the CRC once the record is complete (J-20, J-21). Returns J_OK for a
 * complete valid record (*rl = its length), J_E_TORN for an incomplete record whose present fields are all
 * consistent, otherwise the error of the first failing rule. */
static int examine(j_reader_t *r, const uint8_t *p, size_t avail, uint32_t *rl, uint64_t *work)
{
    const int first = r->off == 0;
    uint32_t L = 0, kind = 0, tx = 0, type = 0, name = 0, ns = 0, i;
    int64_t s[SLOTS_MAX];
    int e;
    *work = min_sz(avail, J_FIXED);
    for (i = 0; i < 4u && i < avail; i++) /* J-3 */
        if (p[i] != MAGIC[i])
            return J_E_MAGIC;
    if (avail >= 6u) { /* J-4: bounds, before anything beyond the fixed part */
        L = rd16(p + 4);
        if (L < J_REC_MIN || L > J_REC_MAX)
            return J_E_LEN;
        *work = min_sz(avail, L);
    }
    if (avail >= 7u && p[6] != J_FMT)
        return J_E_FMT;
    if (avail >= 8u) {
        kind = p[7];
        if (kind != J_KIND_HEADER && kind != J_KIND_ENTRY)
            return J_E_KIND;
        if (first && kind != J_KIND_HEADER)
            return J_E_NO_HEADER; /* J-6 */
        if (!first && kind == J_KIND_HEADER)
            return J_E_DUP_HEADER; /* J-7 */
        if (kind == J_KIND_HEADER && L != J_HDR_LEN)
            return J_E_LEN;
    }
    if (avail >= 12u) { /* J-6 / J-15 */
        uint32_t seq = rd32(p + 8);
        if (first ? seq != 0u : (seq != r->last_seq + 1u || seq == 0u))
            return first ? J_E_HEADER : J_E_SEQ;
    }
    if (avail >= 16u) { /* J-6 / J-13 */
        uint32_t pc = rd32(p + 12);
        if (first ? pc != 0u : pc != r->last_crc)
            return first ? J_E_HEADER : J_E_CHAIN;
    }
    if (avail >= 40u) { /* J-5, J-18 */
        int64_t ts = s64(rd64(p + 32));
        if (ts < 0 || ts > J_TS_MAX)
            return J_E_TS;
        if (!first && same_boot(p + 16, r->last_boot) && ts < r->last_ts)
            return J_E_TIME;
    }
    if (avail >= 44u) { /* J-6 / J-16 */
        tx = rd32(p + 40);
        if (first ? tx != 0u : (tx == 0u || tx < r->last_txid))
            return first ? J_E_HEADER : J_E_TXID;
    }
    if (kind == J_KIND_HEADER) { /* J-6, J-8 */
        if (avail >= 48u && rd32(p + 44) > CORE_POLICY_READINESS_ONLY)
            return J_E_HEADER;
        if (avail >= 52u && rd32(p + 48) > CORE_FN_MAX)
            return J_E_HEADER;
    } else if (kind == J_KIND_ENTRY) {
        if (avail >= 48u) { /* J-17 */
            uint32_t rec = rd32(p + 44);
            if (rec == 0u || (r->last_kind == J_KIND_ENTRY && tx == r->last_txid && rec != r->last_rec + 1u))
                return J_E_REC;
        }
        if (avail >= 49u) {
            type = p[48];
            if (type > CORE_J_NOTE)
                return J_E_ENUM;
        }
        if (avail >= 50u) {
            name = p[49];
            if (j_nslots(type, name, r->hdr.nfn) == 0u)
                return J_E_ENUM;
        }
        if (avail >= 51u && p[50] >= CORE_STATE_COUNT)
            return J_E_ENUM;
        if (avail >= 52u) {
            ns = p[51];
            if (ns != j_nslots(type, name, r->hdr.nfn))
                return J_E_NSLOTS; /* J-9 */
            if (L != 56u + 8u * ns)
                return J_E_LEN; /* J-4: the size the contents define */
        }
    }
    if (avail < 6u || avail < L)
        return J_E_TORN;
    if (kind == J_KIND_ENTRY) { /* complete: slot values (J-9 … J-11) */
        for (i = 0; i < ns; i++)
            s[i] = s64(rd64(p + 52u + 8u * i));
        e = chk_slots(type, name, s, r->hdr.nfn);
        if (e != J_OK)
            return e;
    }
    *work += (uint64_t)L - 4u;
    if (j_crc32c(p, L - 4u) != rd32(p + L - 4u))
        return J_E_CRC; /* J-12 */
    *rl = L;
    return J_OK;
}

static void stop(j_reader_t *r, uint32_t status, uint32_t err)
{
    r->status = status;
    r->err = err;
    r->tail_off = r->off;
    r->tail_len = r->len - r->off;
}

int j_reader_next(j_reader_t *r, j_record_t *out)
{
    const uint8_t *p;
    size_t avail;
    uint32_t L = 0, ns, i;
    uint64_t w = 0;
    int e;
    j_record_t z = {0};
    if (!r || r->status != J_ST_WALKING)
        return 0;
    if (!out || (!r->buf && r->len)) {
        stop(r, J_ST_CORRUPT, J_E_ARG);
        return 0;
    }
    avail = r->len - r->off;
    if (avail == 0u) {
        stop(r, r->off == 0u ? J_ST_EMPTY : J_ST_CLEAN, J_OK);
        return 0;
    }
    p = r->buf + r->off;
    e = examine(r, p, avail, &L, &w);
    r->work += w;
    if (e != J_OK) {
        uint32_t st = e == J_E_TORN         ? J_ST_TORN
                      : r->off == 0u        ? J_ST_NO_HEADER
                      : e == J_E_DUP_HEADER ? J_ST_DUP_HEADER
                                            : J_ST_CORRUPT;
        stop(r, st, (uint32_t)e);
        return 0;
    }
    *out = z;
    out->kind = p[7];
    out->seq = rd32(p + 8);
    out->prev_crc = rd32(p + 12);
    copy_boot(out->boot_id, p + 16);
    out->ts_us = s64(rd64(p + 32));
    out->txid = rd32(p + 40);
    out->crc = rd32(p + L - 4u);
    out->off = r->off;
    out->len = L;
    if (out->kind == J_KIND_HEADER) {
        out->hdr.policy_mode = rd32(p + 44);
        out->hdr.nfn = rd32(p + 48);
        out->hdr.config_digest = rd64(p + 52);
        r->have_hdr = 1;
        r->hdr = out->hdr;
        out->j.fn = CORE_NONE;
    } else {
        int64_t s[SLOTS_MAX];
        ns = p[51];
        for (i = 0; i < ns; i++)
            s[i] = s64(rd64(p + 52u + 8u * i));
        out->state = p[50];
        out->j.rec = rd32(p + 44);
        out->j.txid = out->txid;
        out->j.type = p[48];
        out->j.name = p[49];
        from_slots(out->j.type, out->j.name, s, &out->j);
        r->last_rec = out->j.rec;
    }
    r->last_kind = out->kind;
    r->last_seq = out->seq;
    r->last_crc = out->crc;
    r->last_txid = out->txid;
    copy_boot(r->last_boot, out->boot_id);
    r->last_ts = out->ts_us;
    r->nrec++;
    r->off += L;
    return 1;
}

int j_writer_resume(j_writer_t *w, const j_reader_t *r)
{
    if (!w || !r || r->status == J_ST_WALKING || !r->have_hdr || r->nrec == 0u)
        return J_E_ARG;
    w->started = 1;
    w->nfn = r->hdr.nfn;
    w->next_seq = r->last_seq + 1u;
    w->prev_crc = r->last_crc;
    w->last_txid = r->last_txid;
    w->last_rec = r->last_kind == J_KIND_ENTRY ? r->last_rec : 0u;
    w->nrec = r->nrec;
    copy_boot(w->last_boot, r->last_boot);
    w->last_ts = r->last_ts;
    return J_OK;
}

/* ---- durability gate (J-26, J-27) ---- */
void j_sync_init(j_sync_t *s)
{
    j_sync_t z = {0};
    if (s)
        *s = z;
}

int j_sync_write(j_sync_t *s, uint32_t rec, int ok, uint32_t *deliver, uint32_t *rec_out)
{
    if (!s || !deliver || !rec_out)
        return J_E_ARG;
    *deliver = J_DELIVER_NONE;
    *rec_out = 0;
    if (rec == 0u || rec <= s->last_rec)
        return J_E_REC;
    if (s->broken)
        return J_E_STATE;
    s->last_rec = rec;
    if (!ok) {
        s->broken = 1;
        *deliver = J_DELIVER_JF;
        *rec_out = s->pending ? s->pending_lo : rec;
        s->pending = 0;
        return J_OK;
    }
    if (!s->pending) {
        s->pending = 1;
        s->pending_lo = rec;
    }
    s->pending_hi = rec;
    return J_OK;
}

int j_sync_fsync(j_sync_t *s, int ok, uint32_t *deliver, uint32_t *rec_out)
{
    if (!s || !deliver || !rec_out)
        return J_E_ARG;
    *deliver = J_DELIVER_NONE;
    *rec_out = 0;
    if (s->broken)
        return J_E_STATE;
    if (!s->pending)
        return J_OK;
    s->pending = 0;
    if (ok) {
        *deliver = J_DELIVER_JD;
        *rec_out = s->pending_hi;
        s->durable_rec = s->pending_hi;
        return J_OK;
    }
    s->broken = 1;
    *deliver = J_DELIVER_JF;
    *rec_out = s->pending_lo;
    return J_OK;
}

/* ---- recovery input (J-28) ---- */
int j_recovery_input(const uint8_t *buf, size_t len, const uint8_t cur_boot[J_BOOT_ID_LEN], j_recovery_t *out)
{
    j_recovery_t z = {0};
    j_reader_t r;
    j_record_t x;
    uint32_t i;
    if (!out || !cur_boot || (!buf && len))
        return J_E_ARG;
    *out = z;
    j_reader_init(&r, buf, len);
    while (j_reader_next(&r, &x)) {
        const core_jrec_t *j = &x.j;
        out->has_last = 1;
        copy_boot(out->last_boot, x.boot_id);
        out->last_ts = x.ts_us;
        if (x.kind == J_KIND_HEADER)
            continue;
        if (!out->has_tx || x.txid != out->txid) { /* a new (last) transaction */
            out->has_tx = 1;
            out->txid = x.txid;
            out->intent_mask = 0;
            out->n_open = 0;
            out->open_overflow = 0;
            out->max_aid = 0;
            out->route_switch_ok = 0;
            out->has_rollback = 0;
            out->rollback_reason = 0;
            out->rb_route_restore = out->rb_stop_graceful = out->rb_stop_forced = z.rb_route_restore;
            out->has_terminal = 0;
            out->terminal_name = 0;
        }
        out->last_state = x.state;
        out->last_rec = j->rec;
        if (j->type == CORE_J_INTENT || j->type == CORE_J_DONE) {
            if (j->aid > out->max_aid)
                out->max_aid = j->aid;
        }
        if (j->type == CORE_J_INTENT) {
            out->intent_mask |= 1u << j->kind;
            if (out->n_open < J_OPEN_MAX) {
                out->open[out->n_open].kind = j->kind;
                out->open[out->n_open].aid = j->aid;
                out->n_open++;
            } else {
                out->open_overflow = 1;
            }
        } else if (j->type == CORE_J_DONE) {
            for (i = 0; i < out->n_open; i++)
                if (out->open[i].kind == j->kind && out->open[i].aid == j->aid)
                    break;
            if (i < out->n_open) {
                for (; i + 1u < out->n_open; i++)
                    out->open[i] = out->open[i + 1u];
                out->n_open--;
            }
            if (j->kind == CORE_K_ROUTE_SWITCH && j->result == CORE_RES_OK)
                out->route_switch_ok = 1;
            if (out->has_rollback) { /* C-16: the last rollback-kind DONE after the last DECISION rollback */
                core_rb_done_t *d = j->kind == CORE_K_ROUTE_RESTORE ? &out->rb_route_restore
                                    : j->kind == CORE_K_STOP_GRACEFUL ? &out->rb_stop_graceful
                                    : j->kind == CORE_K_STOP_FORCED ? &out->rb_stop_forced : NULL;
                if (d) {
                    d->present = 1;
                    d->result = j->result;
                    d->cause = j->cause;
                }
            }
        } else if (j->type == CORE_J_DECISION) {
            if (j->name == CORE_D_ROLLBACK) {
                out->has_rollback = 1;
                out->rollback_reason = j->reason;
                out->rb_route_restore = out->rb_stop_graceful = out->rb_stop_forced = z.rb_route_restore;
            } else if (j->name == CORE_D_REJECT || j->name == CORE_D_COMMIT || j->name == CORE_D_TERMINAL) {
                out->has_terminal = 1;
                out->terminal_name = j->name;
            }
        }
    }
    out->status = r.status;
    out->err = r.err;
    out->valid_len = r.off;
    out->tail_off = r.tail_off;
    out->tail_len = r.tail_len;
    out->nrec = r.nrec;
    out->has_header = r.have_hdr;
    out->hdr = r.hdr;
    out->cross_boot = out->has_last && !same_boot(out->last_boot, cur_boot);
    return J_OK;
}

/* ---- J-29: the Q-39 default, simulator only ---- */
int j_q39_default(const j_recovery_t *in, j_q39_t *out)
{
    j_q39_t z = {0};
    if (!in || !out)
        return J_E_ARG;
    *out = z;
    if (!in->has_tx || in->has_terminal)
        return J_OK;
    if (in->max_aid == 0xFFFFFFFFu)
        return J_E_ENUM; /* no aid left for a new action */
    out->restore = (in->intent_mask >> CORE_K_ROUTE_SWITCH) & 1u;
    out->stop = (in->intent_mask >> CORE_K_START) & 1u;
    out->act = out->restore | out->stop;
    out->next_aid = in->max_aid + 1u;
    return J_OK;
}

/* ---- names ---- */
static const char *const ERR_NAMES[] = {"ok",    "magic", "fmt",  "kind",  "len", "ts",  "header", "no_header",
                                        "dup_header", "nslots", "enum", "name", "crc", "chain", "seq", "txid",
                                        "rec",   "time",  "torn", "arg",   "cap", "state"};
static const char *const ST_NAMES[] = {"WALKING", "CLEAN", "EMPTY", "TORN", "CORRUPT", "NO_HEADER", "DUP_HEADER"};
typedef char err_names_complete[sizeof ERR_NAMES / sizeof ERR_NAMES[0] == J_E_COUNT ? 1 : -1];
typedef char st_names_complete[sizeof ST_NAMES / sizeof ST_NAMES[0] == J_ST_COUNT ? 1 : -1];

const char *j_err_name(int err) { return err >= 0 && err < (int)J_E_COUNT ? ERR_NAMES[err] : "?"; }
const char *j_status_name(int status) { return status >= 0 && status < (int)J_ST_COUNT ? ST_NAMES[status] : "?"; }
