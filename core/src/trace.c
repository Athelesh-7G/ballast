/* core/src/trace.c: the canonical decision trace (SPEC §14.1) into a caller buffer, and the names of the
 * enumerations. No allocation, no stdio: every line is built in a local buffer and appended whole. */
#include "core_int.h"

static const char *const STATE_NAMES[] = {"IDLE",     "CHECK",     "IMPORT",   "STAGE",       "START",
                                          "VALIDATE", "PROMOTE",   "WATCH",    "COMMITTED",   "REJECTED",
                                          "ROLLBACK", "ROLLED_BACK", "ATTENTION"};
static const char *const SIG_NAMES[] = {"candidate_ready", "candidate_alive", "candidate_priority", "route_confirmed",
                                        "fn",              "vehicle_mode"};
static const char *const KIND_NAMES[] = {"import",  "stage",         "start",         "route_switch", "remove_previous",
                                         "contain", "route_restore", "stop_graceful", "stop_forced"};
static const char *const JTYPE_NAMES[] = {"INTENT", "DONE", "DECISION", "HOLD", "NOTE"};
static const char *const D_NAMES[] = {"update_request", "check_passed", "reject", "promote",
                                      "rollback",       "commit",       "terminal"};
static const char *const H_NAMES[] = {"precondition", "precondition_changed", "unknown", "route_switch_failed"};
static const char *const N_NAMES[] = {
    "invalid_manifest",     "precondition_restored", "hold_cleared",          "offcpu_not_pass",
    "remove_previous_failed", "containment_not_effective", "report_blocked",   "containment_unavailable",
    "journal_failed",       "out_of_order_time",     "now_out_of_range",      "stale_sample",
    "future_timestamp",     "invalid_sample",        "not_subscribed",        "mode_stale",
    "unknown_completion",   "invalid_completion",    "late_completion",       "obsolete_completion",
    "duplicate_completion", "conflicting_completion", "duplicate_durable",    "unknown_record",
    "conflicting_journal",  "busy",                  "unexpected_event",      "duplicate_event",
    "recovery"}; /* C-11 (SPEC §12.8 RV-4) */
static const char *const R_NAMES[] = {
    "-",                    "target_mismatch",        "running_version_mismatch", "digest_mismatch",
    "precondition_timeout", "check_timeout",          "journal_failed",           "journal_timeout",
    "import_failed",        "stage_failed",           "start_failed",             "candidate_crash",
    "action_timeout",       "route_switch_failed",    "mode_changed_at_switch",   "mode_left_allowed",
    "evidence_fail",        "protected_evidence_unknown", "offcpu_protected_unknown", "readiness_timeout",
    "evidence_unavailable", "watch_evidence_unavailable", "awaiting_first_sample", "never_published",
    "missing_heartbeat",    "stale_sample",           "probe_timeout",            "not_ready",
    "unavailable",          "incomplete",             "route_in_transition",      "mode_not_allowed",
    "error",                "mismatch",               "timeout",                  "mode_unavailable",
    "recovery"}; /* C-11 (SPEC §11) */
static const char *const RES_NAMES[] = {"ok", "failed", "timeout", "unavailable"};
static const char *const CAUSE_NAMES[] = {"-", "error", "mismatch", "candidate_crash", "timeout"};
static const char *const CT_NAMES[] = {"not_needed", "pending", "done", "unavailable", "failed", "timeout"};
static const char *const RT_NAMES[] = {"not_needed", "pending", "restored", "failed", "timeout"};
static const char *const SP_NAMES[] = {"not_needed", "pending", "graceful_done", "forced_pending",
                                       "done",       "failed",  "timeout"};
static const char *const REP_NAMES[] = {"rejected", "rolled_back", "attention", "committed", "promotion_successful"};

#define NAMEOF(tab, v) ((v) < sizeof(tab) / sizeof((tab)[0]) ? (tab)[(v)] : "?")

const char *core_state_name(uint32_t state) { return NAMEOF(STATE_NAMES, state); }

/* ---- a line under construction ---- */
typedef struct {
    char b[1024];
    size_t n;
    uint32_t bad; /* the line did not fit its own buffer */
} line_t;

static void put_s(line_t *l, const char *s)
{
    while (*s) {
        if (l->n + 1 >= sizeof l->b) {
            l->bad = 1;
            return;
        }
        l->b[l->n++] = *s++;
    }
}

static void put_u(line_t *l, uint64_t v)
{
    char d[24];
    size_t k = 0;
    do {
        d[k++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v && k < sizeof d);
    while (k) {
        char t[2];
        t[0] = d[--k];
        t[1] = '\0';
        put_s(l, t);
    }
}

static void put_i(line_t *l, int64_t v)
{
    if (v < 0) {
        put_s(l, "-");
        put_u(l, (uint64_t)(-(v + 1)) + 1u);
    } else {
        put_u(l, (uint64_t)v);
    }
}

static void kv_u(line_t *l, const char *k, uint64_t v)
{
    put_s(l, " ");
    put_s(l, k);
    put_s(l, "=");
    put_u(l, v);
}

static void kv_i(line_t *l, const char *k, int64_t v)
{
    put_s(l, " ");
    put_s(l, k);
    put_s(l, "=");
    put_i(l, v);
}

static void kv_s(line_t *l, const char *k, const char *v)
{
    put_s(l, " ");
    put_s(l, k);
    put_s(l, "=");
    put_s(l, v);
}

/* a name from its table, or the decimal value when outside the enumeration (D3) */
static void kv_name(line_t *l, const char *k, const char *const *tab, size_t n, uint32_t v)
{
    put_s(l, " ");
    put_s(l, k);
    put_s(l, "=");
    if (v < n)
        put_s(l, tab[v]);
    else
        put_u(l, v);
}

static void emit(core_trace_t *t, line_t *l)
{
    size_t i;
    put_s(l, "\n");
    if (!t || !t->buf || t->cap == 0)
        return;
    if (l->bad || t->len + l->n + 1 > t->cap) {
        t->overflow = 1;
        return;
    }
    for (i = 0; i < l->n; i++)
        t->buf[t->len + i] = l->b[i];
    t->len += l->n;
    t->buf[t->len] = '\0';
}

static void line_init(line_t *l)
{
    l->n = 0;
    l->bad = 0;
    l->b[0] = '\0';
}

void core_trace_begin(core_trace_t *t, char *buf, size_t cap)
{
    if (!t)
        return;
    t->buf = buf;
    t->cap = cap;
    t->len = 0;
    t->overflow = 0;
    if (buf && cap)
        buf[0] = '\0';
}

void core_trace_init_line(core_trace_t *t, int64_t now_us, uint32_t txid, uint32_t nfn)
{
    line_t l;
    line_init(&l);
    put_s(&l, "EV 0 ");
    put_i(&l, now_us);
    put_s(&l, " INIT");
    kv_u(&l, "tx", txid);
    kv_u(&l, "nfn", nfn);
    emit(t, &l);
}

/* Q-33: the INIT line names the policy only when it is readiness_only, so full traces stay byte-identical */
void core_trace_init_line_p(core_trace_t *t, int64_t now_us, uint32_t txid, uint32_t nfn, uint32_t policy_mode)
{
    line_t l;
    line_init(&l);
    put_s(&l, "EV 0 ");
    put_i(&l, now_us);
    put_s(&l, " INIT");
    kv_u(&l, "tx", txid);
    kv_u(&l, "nfn", nfn);
    if (policy_mode == CORE_POLICY_READINESS_ONLY)
        kv_s(&l, "policy", "readiness_only");
    emit(t, &l);
}

static void ev_line(line_t *l, uint64_t n, int64_t now, const core_event_t *e)
{
    put_s(l, "EV ");
    put_u(l, n);
    put_s(l, " ");
    put_i(l, now);
    switch (e->type) {
    case CORE_EV_START: {
        const core_manifest_t *m = &e->manifest;
        put_s(l, " START");
        kv_u(l, "update", m->update_id);
        kv_u(l, "from", m->version_from);
        kv_u(l, "to", m->version_to);
        kv_u(l, "running", m->running_version);
        kv_u(l, "modes", m->allowed_modes);
        kv_u(l, "cpu", m->cpu_affinity);
        kv_u(l, "cap", m->priority_cap);
        kv_u(l, "recheck", m->recheck);
        kv_u(l, "window_ms", m->window_ms);
        kv_u(l, "pre_s", m->precondition_timeout_s);
        kv_u(l, "hold_s", m->hold_down_s);
        kv_u(l, "rbw_s", m->rollback_window_s);
        kv_u(l, "ev_s", m->evidence_timeout_s);
        kv_u(l, "wev_s", m->watch_evidence_timeout_s);
        kv_u(l, "probe_ms", m->probe_timeout_ms);
        kv_u(l, "ready_s", m->readiness_timeout_s);
        break;
    }
    case CORE_EV_CHECK:
        put_s(l, " CHECK");
        kv_u(l, "target", e->target_ok);
        kv_u(l, "version", e->version_ok);
        kv_u(l, "digest", e->digest_ok);
        kv_u(l, "mode", e->mode);
        kv_u(l, "seq", e->mode_seq);
        kv_i(l, "ts", e->ts_us);
        break;
    case CORE_EV_CMP:
        put_s(l, " CMP");
        kv_u(l, "tx", e->txid);
        kv_u(l, "aid", e->aid);
        kv_name(l, "kind", KIND_NAMES, CORE_K_COUNT, e->kind);
        kv_u(l, "out", e->out);
        kv_u(l, "backend", e->backend);
        kv_u(l, "running", e->running);
        kv_u(l, "mode", e->mode);
        kv_u(l, "seq", e->mode_seq);
        break;
    case CORE_EV_JD:
    case CORE_EV_JF:
        put_s(l, e->type == CORE_EV_JD ? " JD" : " JF");
        kv_u(l, "rec", e->rec);
        break;
    case CORE_EV_SMP:
        put_s(l, " SMP");
        kv_name(l, "sig", SIG_NAMES, 5u, e->sig);
        if (e->sig == CORE_SIG_FN)
            kv_u(l, "fn", e->fn);
        else
            kv_s(l, "fn", "-");
        kv_i(l, "ts", e->ts_us);
        kv_u(l, "a", e->a);
        kv_u(l, "b", e->b);
        kv_u(l, "c", e->c);
        break;
    case CORE_EV_MODE:
        put_s(l, " MODE");
        kv_u(l, "mode", e->mode);
        kv_u(l, "seq", e->mode_seq);
        kv_i(l, "ts", e->ts_us);
        break;
    case CORE_EV_TICK: put_s(l, " TICK"); break;
    case CORE_EV_CUNAV: put_s(l, " CUNAV"); break;
    default: /* an event type outside the enumeration: its decimal number (as D3) */
        put_s(l, " ");
        put_u(l, e->type);
        break;
    }
}

static void what_fields(line_t *l, const core_jrec_t *j)
{
    if (j->what_cls == CORE_WHAT_SIG)
        kv_name(l, "what", SIG_NAMES, 6u, j->what); /* 5 = vehicle_mode (D8) */
    else if (j->what_cls == CORE_WHAT_KIND)
        kv_name(l, "what", KIND_NAMES, CORE_K_COUNT, j->what);
    else
        kv_s(l, "what", "-");
    if (j->fn == CORE_NONE)
        kv_s(l, "fn", "-");
    else
        kv_u(l, "fn", j->fn);
}

size_t core_shortfall_text(uint32_t route_short, uint32_t stop_short, char *buf, size_t cap)
{
    line_t l;
    size_t i;
    line_init(&l);
    if (route_short == CORE_CAUSE_NONE && stop_short == CORE_CAUSE_NONE)
        put_s(&l, "-");
    if (route_short != CORE_CAUSE_NONE) {
        put_s(&l, "route_not_restored:");
        put_s(&l, NAMEOF(CAUSE_NAMES, route_short));
    }
    if (stop_short != CORE_CAUSE_NONE) {
        if (route_short != CORE_CAUSE_NONE)
            put_s(&l, ",");
        put_s(&l, "candidate_not_stopped:");
        put_s(&l, NAMEOF(CAUSE_NAMES, stop_short));
    }
    if (!buf || cap == 0)
        return 0;
    for (i = 0; i < l.n && i + 1 < cap; i++)
        buf[i] = l.b[i];
    buf[i] = '\0';
    return i;
}

static void j_fields(line_t *l, const core_jrec_t *j)
{
    uint32_t i;
    kv_u(l, "rec", j->rec);
    kv_u(l, "tx", j->txid);
    kv_s(l, "type", NAMEOF(JTYPE_NAMES, j->type));
    switch (j->type) {
    case CORE_J_INTENT:
        kv_s(l, "name", NAMEOF(KIND_NAMES, j->kind));
        kv_u(l, "aid", j->aid);
        break;
    case CORE_J_DONE:
        kv_s(l, "name", NAMEOF(KIND_NAMES, j->kind));
        kv_u(l, "aid", j->aid);
        kv_s(l, "result", NAMEOF(RES_NAMES, j->result));
        kv_s(l, "cause", NAMEOF(CAUSE_NAMES, j->cause));
        break;
    case CORE_J_HOLD:
        kv_s(l, "name", NAMEOF(H_NAMES, j->name));
        what_fields(l, j);
        kv_s(l, "reason", NAMEOF(R_NAMES, j->reason));
        break;
    case CORE_J_NOTE:
        kv_s(l, "name", NAMEOF(N_NAMES, j->name));
        kv_u(l, "ref", j->ref);
        break;
    default: /* DECISION */
        kv_s(l, "name", NAMEOF(D_NAMES, j->name));
        switch (j->name) {
        case CORE_D_UPDATE_REQUEST:
            kv_u(l, "update", j->u1);
            kv_u(l, "from", j->u2);
            kv_u(l, "to", j->u3);
            break;
        case CORE_D_CHECK_PASSED:
            kv_u(l, "mode", j->u1);
            kv_u(l, "seq", j->u2);
            break;
        case CORE_D_REJECT:
            kv_s(l, "reason", NAMEOF(R_NAMES, j->reason));
            kv_u(l, "ignored", j->ignored);
            kv_u(l, "suppressed", j->suppressed);
            break;
        case CORE_D_PROMOTE:
            kv_i(l, "hold_us", j->dur_us);
            for (i = 0; i < j->nfn && i < CORE_FN_MAX; i++) {
                put_s(l, " f");
                put_u(l, i);
                put_s(l, "=");
                put_u(l, j->win[i][0]);
                put_s(l, "/");
                put_u(l, j->win[i][1]);
                put_s(l, "/");
                put_u(l, j->win[i][2]);
            }
            break;
        case CORE_D_ROLLBACK:
            kv_s(l, "reason", NAMEOF(R_NAMES, j->reason));
            what_fields(l, j);
            kv_i(l, "m1", j->m1);
            kv_i(l, "m2", j->m2);
            kv_i(l, "m3", j->m3);
            kv_s(l, "contain", NAMEOF(CT_NAMES, j->contain));
            kv_s(l, "route", NAMEOF(RT_NAMES, j->route));
            kv_s(l, "stop", NAMEOF(SP_NAMES, j->stop));
            break;
        case CORE_D_COMMIT:
            kv_i(l, "pass_us", j->dur_us);
            kv_u(l, "offcpu", j->offcpu);
            kv_u(l, "ignored", j->ignored);
            kv_u(l, "suppressed", j->suppressed);
            break;
        default: { /* terminal */
            char sf[96];
            kv_s(l, "outcome", core_state_name(j->outcome));
            kv_s(l, "contain", NAMEOF(CT_NAMES, j->contain));
            kv_s(l, "route", NAMEOF(RT_NAMES, j->route));
            kv_s(l, "stop", NAMEOF(SP_NAMES, j->stop));
            core_shortfall_text(j->route_short, j->stop_short, sf, sizeof sf);
            kv_s(l, "shortfall", sf);
            kv_s(l, "left", j->left == 0u ? "-"
                            : j->left == CORE_LEFT_IMAGE ? "image"
                            : j->left == CORE_LEFT_CONTAINER ? "container"
                                                             : "image,container");
            kv_u(l, "ignored", j->ignored);
            kv_u(l, "suppressed", j->suppressed);
            break;
        }
        }
        break;
    }
}

/* the ST and AC lines of one step (§14.1) */
static void st_ac_lines(core_trace_t *t, uint64_t step_no, const core_output_t *out)
{
    line_t l;
    uint32_t i;
    for (i = 0; i < out->n_trans && i < CORE_TRANS_MAX; i++) {
        line_init(&l);
        put_s(&l, "ST ");
        put_u(&l, step_no);
        put_s(&l, " ");
        put_s(&l, core_state_name(out->trans[i].from));
        put_s(&l, " ");
        put_s(&l, core_state_name(out->trans[i].to));
        emit(t, &l);
    }
    for (i = 0; i < out->n_act && i < CORE_ACT_CAP_MAX; i++) {
        const core_action_t *a = &out->act[i];
        line_init(&l);
        put_s(&l, "AC ");
        put_u(&l, step_no);
        put_s(&l, " ");
        put_u(&l, i);
        if (a->cls == CORE_ACT_J) {
            put_s(&l, " J");
            j_fields(&l, &a->j);
        } else if (a->cls == CORE_ACT_EFF) {
            put_s(&l, " EFF");
            kv_s(&l, "kind", NAMEOF(KIND_NAMES, a->eff.kind));
            kv_u(&l, "tx", a->eff.txid);
            kv_u(&l, "aid", a->eff.aid);
            kv_i(&l, "deadline", a->eff.deadline_us);
            kv_u(&l, "arg", a->eff.arg);
        } else {
            put_s(&l, " REPORT");
            kv_u(&l, "tx", a->rep.txid);
            kv_s(&l, "what", NAMEOF(REP_NAMES, a->rep.what));
            kv_u(&l, "rec", a->rep.rec);
        }
        emit(t, &l);
    }
}

void core_trace_step(core_trace_t *t, uint64_t step_no, int64_t now_us, const core_event_t *ev,
                     const core_output_t *out)
{
    line_t l;
    if (!t || !ev)
        return;
    line_init(&l);
    ev_line(&l, step_no, now_us, ev);
    emit(t, &l);
    if (out)
        st_ac_lines(t, step_no, out);
}

/* §14.1 RECOVER line (C-11, SPEC §12.8): the journal facts the recovery decided on; tx=- and zeros without a
 * transaction; intents as forward kind names in §3.1 order */
/* C-16: `-` or result:cause of a rollback-kind DONE in the RECOVER line */
static void rb_done_kv(line_t *l, const char *key, uint32_t tx, const core_rb_done_t *d)
{
    put_s(l, " ");
    put_s(l, key);
    put_s(l, "=");
    if (!tx || !d->present) {
        put_s(l, "-");
        return;
    }
    put_s(l, d->result < 4u ? RES_NAMES[d->result] : "?");
    put_s(l, ":");
    put_s(l, d->cause < 5u ? CAUSE_NAMES[d->cause] : "?");
}

void core_trace_recover(core_trace_t *t, uint64_t step_no, int64_t now_us, const core_recovery_in_t *in,
                        const core_output_t *out)
{
    line_t l;
    uint32_t k, first = 1, tx;
    if (!t || !in)
        return;
    tx = in->has_tx ? 1u : 0u;
    line_init(&l);
    put_s(&l, "EV ");
    put_u(&l, step_no);
    put_s(&l, " ");
    put_i(&l, now_us);
    put_s(&l, " RECOVER");
    if (tx)
        kv_u(&l, "tx", in->txid);
    else
        kv_s(&l, "tx", "-");
    kv_u(&l, "last", tx ? in->last_rec : 0u);
    kv_u(&l, "aid", tx ? in->max_aid : 0u);
    put_s(&l, " intents=");
    for (k = CORE_K_IMPORT; k <= CORE_K_REMOVE_PREVIOUS; k++)
        if (tx && ((in->intent_mask >> k) & 1u)) {
            if (!first)
                put_s(&l, ",");
            put_s(&l, KIND_NAMES[k]);
            first = 0;
        }
    if (first)
        put_s(&l, "-");
    kv_u(&l, "terminal", tx ? in->has_terminal : 0u);
    kv_u(&l, "recovery", tx ? in->has_recovery : 0u);
    rb_done_kv(&l, "route_restore", tx, &in->route_restore); /* C-16, §14.1 */
    rb_done_kv(&l, "stop_graceful", tx, &in->stop_graceful);
    rb_done_kv(&l, "stop_forced", tx, &in->stop_forced);
    emit(t, &l);
    if (out)
        st_ac_lines(t, step_no, out);
}
