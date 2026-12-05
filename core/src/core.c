/* core/src/core.c: core_init and core_step: dispatch, the forward lifecycle, journal events, completions and the
 * TICK evaluation order (SPEC §4, §6, §7, §12). Pure C11; the caller owns every structure. */
#include "core_int.h"

int core_init(core_state_t *st, uint32_t txid, uint32_t nfn, const core_profile_t *prof, const core_config_t *cfg,
              int64_t now_us)
{
    uint32_t i;
    if (!st || !prof || !cfg)
        return CORE_E_ARG;
    if (!core_config_valid(cfg) || !core_profiles_valid(nfn, prof) || now_us < 0 || now_us > CORE_NOW_MAX_US)
        return CORE_E_CONFIG;
    {
        core_state_t z = {0};
        *st = z;
    }
    st->cfg = *cfg;
    st->nfn = nfn;
    for (i = 0; i < nfn; i++) {
        st->prof[i] = prof[i];
        st->fn[i].subscribed = 1; /* protected functions: subscribed at the supervisor's start (§9.2, Q-3) */
        st->fn[i].t_sub_us = now_us;
    }
    st->txid = txid;
    st->state = CORE_IDLE;
    st->phase = CORE_PH_NONE;
    st->last_now_us = now_us;
    st->next_aid = 1;
    st->next_rec = 1;
    st->rb_contain_aid = st->rb_route_aid = st->rb_graceful_aid = st->rb_forced_aid = 0;
    return CORE_OK;
}

/* ---------------------------------------------------------------- helpers */

static core_jrec_t *decision(cx_t *c, uint32_t name) { return cx_j(c, CORE_J_DECISION, name); }

static void hold_mode(cx_t *c, uint32_t name)
{
    core_jrec_t *h = cx_j(c, CORE_J_HOLD, name);
    h->reason = cx_mode_hold_reason(c->s); /* §3.6: mode_not_allowed or (D8) mode_unavailable */
    c->s->pre_hold = 1;
    c->s->pre_hold_since_us = c->now;
}

/* REJECTED terminal (T-04, T-07, T-08, T-09) */
static void reject(cx_t *c, uint32_t reason)
{
    core_state_t *s = c->s;
    core_jrec_t *d = decision(c, CORE_D_REJECT);
    d->reason = reason;
    d->ignored = s->ignored_events;
    d->suppressed = s->ignored_suppressed;
    s->term_rec = d->rec;
    s->term_emit_us = c->now;
    s->term_what = CORE_REP_REJECTED;
    s->phase = CORE_PH_NONE;
    s->pre_hold = 0;
    cx_trans(c, CORE_REJECTED);
    c->ended = 1;
}

/* a forward action: INTENT (aid allocated), awaited until durable (§12.2) */
static void fwd_begin(cx_t *c, uint32_t kind)
{
    core_state_t *s = c->s;
    core_act_entry_t *a = cx_act_new(c, kind);
    core_jrec_t *r = cx_j(c, CORE_J_INTENT, kind);
    r->kind = kind;
    r->aid = a->aid;
    s->fwd_kind = kind;
    s->fwd_aid = a->aid;
    s->fwd_intent_rec = r->rec;
    s->awaiting = 1;
    s->awaited_rec = r->rec;
    s->awaited_deadline_us = c->now + cx_ms(s->cfg.journal_timeout_ms);
    s->phase = CORE_PH_INTENT_WAIT;
}

/* T-10 / T-12: emit the forward effect; the history flag is set at emission (§3.9) */
static void fwd_effect(cx_t *c)
{
    core_state_t *s = c->s;
    core_act_entry_t *a = cx_act_find(s, s->fwd_aid);
    uint32_t arg = 0;
    if (!a)
        return;
    a->issued = 1;
    a->deadline_us = c->now + cx_timeout_us(s, a->kind);
    switch (a->kind) {
    case CORE_K_IMPORT: s->import_attempted = 1; break;
    case CORE_K_STAGE: s->stage_attempted = 1; break;
    case CORE_K_START: s->start_attempted = 1; break;
    default: /* route_switch */
        s->route_switch_attempted = 1;
        s->seq_pre = s->mode_seq;
        arg = s->seq_pre;
        break;
    }
    s->phase = CORE_PH_EFFECT_WAIT;
    s->pre_hold = 0;
    if (a->kind == CORE_K_ROUTE_SWITCH)
        cx_subscribe(s, CORE_SIG_ROUTE, c->now); /* the expected backend changes (Q-17) */
    cx_eff(c, a->kind, a->aid, a->deadline_us, arg);
}

static void check_passed(cx_t *c)
{
    core_state_t *s = c->s;
    core_jrec_t *d = decision(c, CORE_D_CHECK_PASSED);
    d->u1 = s->mode;
    d->u2 = s->mode_seq;
    s->check_passed = 1;
    s->check_passed_rec = d->rec;
    s->pre_hold = 0;
    cx_trans(c, CORE_IMPORT);
    fwd_begin(c, CORE_K_IMPORT);
}

static int recheck_applies(const core_state_t *s)
{
    return (s->state == CORE_START && (s->man.recheck & CORE_RECHECK_START)) ||
           (s->state == CORE_PROMOTE && (s->man.recheck & CORE_RECHECK_PROMOTE));
}

/* ---------------------------------------------------------------- rollback causes (§7.4) */

typedef struct {
    uint32_t reason, what_cls, what, fn;
    int64_t m1, m2, m3;
} cause_t;

enum { EV_VALIDATE = 1, EV_PROMOTE, EV_WATCH };

static int sig_of(uint32_t i, uint32_t *sig, uint32_t *fn)
{
    *sig = i < CORE_NSIG_CAND ? i : CORE_SIG_FN;
    *fn = i < CORE_NSIG_CAND ? 0u : i - CORE_NSIG_CAND;
    return 1;
}

static void set_cause(cause_t *k, uint32_t reason, uint32_t sig, uint32_t fn, int64_t m1, int64_t m2, int64_t m3)
{
    k->reason = reason;
    k->what_cls = CORE_WHAT_SIG;
    k->what = sig;
    k->fn = sig == CORE_SIG_FN ? fn : CORE_NONE;
    k->m1 = m1;
    k->m2 = m2;
    k->m3 = m3;
}

/* first FAIL in canonical order of the set (T-21, T-41) */
static int find_fail(const core_state_t *s, uint32_t set, int64_t now, cause_t *k)
{
    uint32_t i, sig, fn;
    for (i = 0; i < CORE_NSIG_CAND + s->nfn; i++) {
        sig_of(i, &sig, &fn);
        if (sig == CORE_SIG_FN && set == CORE_SET_C && !cx_colocated(s, fn))
            continue;
        if (!cx_consulted(s, sig)) /* D9 */
            continue;
        if (core_signal_status(s, sig, fn, now, NULL) == CORE_FAIL) {
            const core_sig_t *g = cx_sig_c(s, sig, fn);
            set_cause(k, CORE_R_EVIDENCE_FAIL, sig, fn, g->m1, g->m2, g->m3);
            return 1;
        }
    }
    return 0;
}

/* lowest function (co-located or off-CPU) whose el reached the threshold */
static int find_fn_timer(const core_state_t *s, int colocated, int64_t thr, int64_t now, uint32_t reason, cause_t *k)
{
    uint32_t f;
    if (!cx_consulted(s, CORE_SIG_FN)) /* D9 */
        return 0;
    for (f = 0; f < s->nfn; f++) {
        int64_t el;
        if ((cx_colocated(s, f) != 0) != (colocated != 0))
            continue;
        el = core_signal_elapsed(s, CORE_SIG_FN, f, now);
        if (el >= thr) {
            set_cause(k, reason, CORE_SIG_FN, f, el, thr, 0);
            return 1;
        }
    }
    return 0;
}

static int find_sig_timer(const core_state_t *s, uint32_t first, uint32_t last, int64_t thr, int64_t now,
                          uint32_t reason, cause_t *k)
{
    uint32_t sig;
    for (sig = first; sig <= last; sig++) {
        int64_t el = core_signal_elapsed(s, sig, 0, now);
        if (!cx_consulted(s, sig)) /* D9 */
            continue;
        if (el >= thr) {
            set_cause(k, reason, sig, 0, el, thr, 0);
            return 1;
        }
    }
    return 0;
}

static void mode_cause(const core_state_t *s, cause_t *k)
{
    k->reason = CORE_R_MODE_LEFT_ALLOWED;
    k->what_cls = CORE_WHAT_NONE;
    k->what = 0;
    k->fn = CORE_NONE;
    k->m1 = s->mode;
    k->m2 = s->mode_seq;
    k->m3 = 0;
}

/* every rollback cause of the state / phase, the first in the priority order of §7.4 */
static int find_cause(const core_state_t *s, int where, int64_t now, cause_t *k)
{
    const core_manifest_t *m = &s->man;
    int watch = where == EV_WATCH;
    int pre_timeout = where == EV_VALIDATE ? s->pre_hold != 0
                      : where == EV_PROMOTE ? s->phase == CORE_PH_PRE_HOLD
                                            : 0;
    int mode_rule = watch || (where == EV_PROMOTE && s->phase == CORE_PH_DONE_WAIT);
    if (find_fail(s, watch ? CORE_SET_C : CORE_SET_P, now, k))
        return 1;
    if (cx_consulted(s, CORE_SIG_FN)) { /* co-located functions: each with its own unknown_reaction_ms */
        uint32_t f;
        for (f = 0; f < s->nfn; f++) {
            int64_t thr = cx_ms(s->prof[f].unknown_reaction_ms), el;
            if (!cx_colocated(s, f))
                continue;
            el = core_signal_elapsed(s, CORE_SIG_FN, f, now);
            if (el >= thr) {
                set_cause(k, CORE_R_PROTECTED_EVIDENCE_UNKNOWN, CORE_SIG_FN, f, el, thr, 0);
                return 1;
            }
        }
    }
    if (mode_rule && !cx_mode_allowed(s)) {
        mode_cause(s, k);
        return 1;
    }
    if (!watch) {
        if (find_fn_timer(s, 0, cx_s(m->evidence_timeout_s), now, CORE_R_OFFCPU_PROTECTED_UNKNOWN, k))
            return 1;
        if (find_sig_timer(s, CORE_SIG_READY, CORE_SIG_READY, cx_s(m->readiness_timeout_s), now,
                           CORE_R_READINESS_TIMEOUT, k))
            return 1;
        if (find_sig_timer(s, CORE_SIG_ALIVE, CORE_SIG_ROUTE, cx_s(m->evidence_timeout_s), now,
                           CORE_R_EVIDENCE_UNAVAILABLE, k))
            return 1;
    } else if (find_sig_timer(s, CORE_SIG_READY, CORE_SIG_ROUTE, cx_s(m->watch_evidence_timeout_s), now,
                              CORE_R_WATCH_EVIDENCE_UNAVAILABLE, k)) {
        return 1;
    }
    if (cx_restricted(s) && s->mode_known) { /* T-69 (VALIDATE, PROMOTE via T-39), T-70 (WATCH): D8 */
        int64_t thr = cx_s(watch ? m->watch_evidence_timeout_s : m->evidence_timeout_s), el = now - s->mode_ts_us;
        if (el >= thr) {
            set_cause(k, CORE_R_MODE_UNAVAILABLE, CORE_SIG_MODE, 0, el, thr, 0);
            return 1;
        }
    }
    if (pre_timeout && now - s->pre_hold_since_us >= cx_s(m->precondition_timeout_s)) {
        k->reason = CORE_R_PRECONDITION_TIMEOUT;
        k->what_cls = CORE_WHAT_NONE;
        k->what = 0;
        k->fn = CORE_NONE;
        k->m1 = now - s->pre_hold_since_us;
        k->m2 = cx_s(m->precondition_timeout_s);
        k->m3 = 0;
        return 1;
    }
    return 0;
}

static void rollback_cause(cx_t *c, const cause_t *k)
{
    cx_rb_enter(c, k->reason, k->what_cls, k->what, k->fn, k->m1, k->m2, k->m3);
}

static void rollback_kind(cx_t *c, uint32_t reason, uint32_t kind, uint32_t aid)
{
    cx_rb_enter(c, reason, CORE_WHAT_KIND, kind, CORE_NONE, aid, 0, 0);
}

static void rollback_plain(cx_t *c, uint32_t reason, int64_t m1, int64_t m2)
{
    cx_rb_enter(c, reason, CORE_WHAT_NONE, 0, CORE_NONE, m1, m2, 0);
}

/* ---------------------------------------------------------------- TICK (§7.2) */

static void tick_validate(cx_t *c)
{
    core_state_t *s = c->s;
    const core_manifest_t *m = &s->man;
    int64_t now = c->now;
    cause_t k;
    uint32_t pset, i, sig, fn, r = CORE_R_NONE;
    int promote_met, mode_ok, unk = 0;
    int64_t hs;
    if (find_cause(s, EV_VALIDATE, now, &k)) {
        rollback_cause(c, &k);
        return;
    }
    pset = core_set_status(s, CORE_SET_P, now);
    hs = s->hold_set ? s->hold_since_us : now;
    promote_met = pset == CORE_PASS && now - hs >= cx_s(m->hold_down_s);
    mode_ok = cx_mode_usable(s, now);
    /* T-32 */
    if (s->pre_hold && mode_ok && !promote_met) {
        cx_note(c, CORE_N_PRECONDITION_RESTORED, 0);
        s->pre_hold = 0;
    }
    /* T-26 / T-27 */
    for (i = 0; i < CORE_NSIG_CAND + s->nfn; i++) {
        sig_of(i, &sig, &fn);
        if (!cx_consulted(s, sig)) /* D9 */
            continue;
        if (core_signal_status(s, sig, fn, now, &r) == CORE_UNKNOWN) {
            unk = 1;
            break;
        }
    }
    if (!unk && cx_mode_member_unknown(s, now)) { /* T-71: the vehicle_mode member, last in canonical order (D8) */
        unk = 1;
        sig = CORE_SIG_MODE;
        fn = 0;
        r = CORE_R_MODE_UNAVAILABLE;
    }
    if (unk) {
        uint32_t kfn = sig == CORE_SIG_FN ? fn : CORE_NONE;
        if (!s->last_hold_set || s->last_hold_sig != sig || s->last_hold_fn != kfn || s->last_hold_reason != r) {
            core_jrec_t *h = cx_j(c, CORE_J_HOLD, CORE_H_UNKNOWN);
            h->what_cls = CORE_WHAT_SIG;
            h->what = sig;
            h->fn = kfn;
            h->reason = r;
            s->last_hold_set = 1;
            s->last_hold_sig = sig;
            s->last_hold_fn = kfn;
            s->last_hold_reason = r;
        }
    } else if (s->last_hold_set) {
        cx_note(c, CORE_N_HOLD_CLEARED, 0);
        s->last_hold_set = 0;
    }
    /* T-28 */
    if (pset == CORE_PASS && !s->hold_set) {
        s->hold_set = 1;
        s->hold_since_us = now;
    }
    /* T-30 / T-31 */
    if (promote_met) {
        if (!(m->recheck & CORE_RECHECK_PROMOTE) || mode_ok) {
            core_jrec_t *d;
            if (s->pre_hold) {
                cx_note(c, CORE_N_PRECONDITION_RESTORED, 0);
                s->pre_hold = 0;
            }
            d = decision(c, CORE_D_PROMOTE);
            d->dur_us = now - s->hold_since_us;
            d->nfn = s->nfn;
            for (i = 0; i < s->nfn; i++) {
                d->win[i][0] = (uint32_t)s->fn[i].m1;
                d->win[i][1] = (uint32_t)s->fn[i].m2;
                d->win[i][2] = (uint32_t)s->fn[i].m3;
            }
            s->promote_hold_since_us = s->hold_since_us;
            cx_trans(c, CORE_PROMOTE);
            fwd_begin(c, CORE_K_ROUTE_SWITCH);
        } else if (!s->pre_hold) {
            hold_mode(c, CORE_H_PRECONDITION_CHANGED);
        }
    }
}

static void tick_watch(cx_t *c)
{
    core_state_t *s = c->s;
    const core_manifest_t *m = &s->man;
    int64_t now = c->now;
    cause_t k;
    uint32_t f;
    if (find_cause(s, EV_WATCH, now, &k)) {
        rollback_cause(c, &k);
        return;
    }
    /* T-45: off-CPU functions are noted, never block (not consulted under readiness_only, D9) */
    for (f = 0; f < s->nfn && cx_consulted(s, CORE_SIG_FN); f++) {
        uint32_t bit = 1u << f;
        if (cx_colocated(s, f))
            continue;
        if (core_signal_status(s, CORE_SIG_FN, f, now, NULL) != CORE_PASS) {
            if (!(s->offcpu_noted_mask & bit)) {
                cx_note(c, CORE_N_OFFCPU_NOT_PASS, f);
                s->offcpu_noted_mask |= bit;
                s->offcpu_mask |= bit;
            }
        } else {
            s->offcpu_noted_mask &= ~bit;
        }
    }
    if (core_set_status(s, CORE_SET_C, now) == CORE_PASS) {
        if (!s->cpass_set) { /* the WATCH counterpart of T-28 (D6) */
            s->cpass_set = 1;
            s->cpass_since_us = now;
        }
        /* T-46 */
        if (now - s->cpass_since_us >= cx_s(m->rollback_window_s) && now - s->t_watch_us >= cx_s(m->rollback_window_s)) {
            core_jrec_t *d = decision(c, CORE_D_COMMIT);
            core_act_entry_t *a;
            core_jrec_t *r;
            d->dur_us = now - s->cpass_since_us;
            d->offcpu = s->offcpu_mask;
            d->ignored = s->ignored_events;
            d->suppressed = s->ignored_suppressed;
            s->term_rec = d->rec;
            s->term_emit_us = now;
            s->term_what = CORE_REP_COMMITTED;
            cx_trans(c, CORE_COMMITTED);
            s->phase = CORE_PH_NONE;
            a = cx_act_new(c, CORE_K_REMOVE_PREVIOUS);
            r = cx_j(c, CORE_J_INTENT, CORE_K_REMOVE_PREVIOUS);
            r->kind = CORE_K_REMOVE_PREVIOUS;
            r->aid = a->aid;
            s->remove_aid = a->aid;
            s->remove_intent_rec = r->rec;
            c->ended = 1;
        }
    }
}

static void tick_promote(cx_t *c)
{
    core_state_t *s = c->s;
    cause_t k;
    if (find_cause(s, EV_PROMOTE, c->now, &k)) {
        rollback_cause(c, &k);
        return;
    }
    if (s->phase == CORE_PH_PRE_HOLD && cx_mode_usable(s, c->now)) { /* T-12 */
        cx_note(c, CORE_N_PRECONDITION_RESTORED, 0);
        fwd_effect(c);
    }
}

/* a forward or remove_previous effect reached its deadline (T-19, T-38, T-48) */
static void fwd_timeout(cx_t *c, core_act_entry_t *a)
{
    core_jrec_t *d;
    a->status = CORE_AS_RESOLVED;
    a->resolution = CORE_ARES_TIMEOUT;
    d = cx_j(c, CORE_J_DONE, a->kind);
    d->kind = a->kind;
    d->aid = a->aid;
    d->result = CORE_RES_TIMEOUT;
    d->cause = CORE_CAUSE_TIMEOUT;
    if (a->kind == CORE_K_REMOVE_PREVIOUS) {
        cx_note(c, CORE_N_REMOVE_PREVIOUS_FAILED, a->aid);
        return;
    }
    if (a->kind == CORE_K_ROUTE_SWITCH) {
        core_jrec_t *h = cx_j(c, CORE_J_HOLD, CORE_H_ROUTE_SWITCH_FAILED);
        h->reason = CORE_R_TIMEOUT;
    }
    rollback_kind(c, CORE_R_ACTION_TIMEOUT, a->kind, a->aid);
}

static void on_tick(cx_t *c)
{
    core_state_t *s = c->s;
    int64_t now = c->now;
    uint32_t i;
    /* 1. awaited journal record (T-20 journal_timeout) */
    if (s->awaiting && s->state >= CORE_IMPORT && s->state <= CORE_WATCH && now >= s->awaited_deadline_us)
        rollback_plain(c, CORE_R_JOURNAL_TIMEOUT, s->awaited_rec, 0);
    /* 2. effect deadlines, ascending aid (the table is in aid order) */
    for (i = 0; !c->ended && i < s->n_actions && i < CORE_ACTION_MAX; i++) {
        core_act_entry_t *a = &s->actions[i];
        if (!a->issued || a->status != CORE_AS_OUTSTANDING || now < a->deadline_us)
            continue;
        if (a->kind <= CORE_K_REMOVE_PREVIOUS)
            fwd_timeout(c, a);
        else
            cx_rb_timeout(c, a);
    }
    /* 3. state rules */
    if (!c->ended) {
        switch (s->state) {
        case CORE_CHECK:
            if (s->phase == CORE_PH_CHECK_AWAIT) {
                if (now - s->t_check_us >= cx_ms(s->cfg.check_timeout_ms))
                    reject(c, CORE_R_CHECK_TIMEOUT); /* T-08 */
            } else if (now - s->pre_hold_since_us >= cx_s(s->man.precondition_timeout_s)) {
                reject(c, CORE_R_PRECONDITION_TIMEOUT); /* T-07 */
            } else if (cx_mode_usable(s, now)) {
                check_passed(c); /* T-06 */
            }
            break;
        case CORE_START:
            if (s->phase == CORE_PH_PRE_HOLD) {
                if (now - s->pre_hold_since_us >= cx_s(s->man.precondition_timeout_s))
                    rollback_plain(c, CORE_R_PRECONDITION_TIMEOUT, now - s->pre_hold_since_us,
                                   cx_s(s->man.precondition_timeout_s)); /* T-13 */
                else if (cx_mode_usable(s, now)) { /* T-12 */
                    cx_note(c, CORE_N_PRECONDITION_RESTORED, 0);
                    fwd_effect(c);
                }
            }
            break;
        case CORE_VALIDATE: tick_validate(c); break;
        case CORE_PROMOTE: tick_promote(c); break;
        case CORE_WATCH: tick_watch(c); break;
        default: break;
        }
    }
    /* 4. ROLLBACK terminal check */
    cx_rb_terminal_check(c);
    /* 5. terminal states: T-58 */
    if (cx_terminal(s->state) && !s->report_done && !s->report_blocked_noted &&
        now - s->term_emit_us >= cx_ms(s->cfg.journal_timeout_ms)) {
        cx_note(c, CORE_N_REPORT_BLOCKED, s->term_rec);
        s->report_blocked_noted = 1;
    }
}

/* ---------------------------------------------------------------- journal events (§12.5) */

static void on_durable(cx_t *c)
{
    core_state_t *s = c->s;
    if (s->awaiting && s->durable_upto >= s->awaited_rec) {
        s->awaiting = 0;
        if (cx_forward(s->state) && s->phase == CORE_PH_INTENT_WAIT) {
            if (recheck_applies(s) && !cx_mode_usable(s, c->now)) { /* T-11, T-73 */
                hold_mode(c, CORE_H_PRECONDITION_CHANGED);
                s->phase = CORE_PH_PRE_HOLD;
            } else {
                fwd_effect(c); /* T-10 */
            }
        } else if (s->phase == CORE_PH_DONE_WAIT) {
            switch (s->state) {
            case CORE_IMPORT: /* T-15 */
                cx_trans(c, CORE_STAGE);
                fwd_begin(c, CORE_K_STAGE);
                break;
            case CORE_STAGE: /* T-16 */
                cx_trans(c, CORE_START);
                fwd_begin(c, CORE_K_START);
                cx_subscribe(s, CORE_SIG_ALIVE, c->now);
                break;
            case CORE_START: /* T-17: the candidate evidence epoch (Q-42): candidate-scoped signals restart here, so a
                              * sample taken during START no longer counts (T-81); protected functions do not */
                cx_subscribe(s, CORE_SIG_ALIVE, c->now);
                cx_subscribe(s, CORE_SIG_READY, c->now);
                cx_subscribe(s, CORE_SIG_PRIORITY, c->now);
                cx_subscribe(s, CORE_SIG_ROUTE, c->now);
                s->hold_set = 0;
                s->last_hold_set = 0;
                s->pre_hold = 0;
                s->phase = CORE_PH_NONE;
                cx_trans(c, CORE_VALIDATE);
                break;
            case CORE_PROMOTE: /* T-35 */
                cx_report(c, CORE_REP_PROMOTION_SUCCESSFUL, s->awaited_rec);
                s->t_watch_us = c->now;
                s->cpass_set = 0;
                s->offcpu_noted_mask = s->offcpu_mask = 0;
                s->phase = CORE_PH_NONE;
                cx_trans(c, CORE_WATCH);
                break;
            default:
                break;
            }
        }
    }
    if (s->state == CORE_COMMITTED && s->remove_aid != 0u && s->durable_upto >= s->remove_intent_rec) { /* T-47 */
        core_act_entry_t *a = cx_act_find(s, s->remove_aid);
        if (a && !a->issued && a->status == CORE_AS_OUTSTANDING) {
            a->issued = 1;
            a->deadline_us = c->now + cx_timeout_us(s, a->kind);
            cx_eff(c, a->kind, a->aid, a->deadline_us, 0);
        }
    }
    if (cx_terminal(s->state) && !s->report_done && !s->journal_broken && s->durable_upto >= s->term_rec) { /* T-57 */
        cx_report(c, s->term_what, s->term_rec);
        s->report_done = 1;
    }
}

static void on_jd(cx_t *c, uint32_t rec)
{
    core_state_t *s = c->s;
    if (rec >= s->next_rec)
        cx_ignore(c, CORE_N_UNKNOWN_RECORD, rec);
    else if (rec <= s->durable_upto)
        cx_ignore(c, CORE_N_DUPLICATE_DURABLE, rec);
    else if (s->journal_broken && rec >= s->failed_rec)
        cx_ignore(c, CORE_N_CONFLICTING_JOURNAL, rec);
    else {
        s->durable_upto = rec;
        on_durable(c);
    }
}

static void on_jf(cx_t *c, uint32_t rec)
{
    core_state_t *s = c->s;
    if (rec == 0u || rec >= s->next_rec)
        cx_ignore(c, CORE_N_UNKNOWN_RECORD, rec);
    else if (rec <= s->durable_upto)
        cx_ignore(c, CORE_N_CONFLICTING_JOURNAL, rec);
    else if (s->journal_broken)
        cx_ignore(c, CORE_N_DUPLICATE_EVENT, rec);
    else if (s->state == CORE_IDLE)
        cx_ignore(c, CORE_N_UNKNOWN_RECORD, rec);
    else {
        s->journal_broken = 1;
        s->failed_rec = rec;
        if (s->state == CORE_CHECK)
            reject(c, CORE_R_JOURNAL_FAILED); /* T-09 */
        else if (s->state >= CORE_IMPORT && s->state <= CORE_WATCH)
            rollback_plain(c, CORE_R_JOURNAL_FAILED, rec, 0); /* T-20 */
        else
            cx_note(c, CORE_N_JOURNAL_FAILED, rec); /* T-65 */
    }
}

/* ---------------------------------------------------------------- completions (§12.3, §5.3) */

static int out_valid(const core_event_t *e)
{
    switch (e->kind) {
    case CORE_K_CONTAIN:
        return e->out >= 1u && e->out <= 4u;
    case CORE_K_START:
    case CORE_K_STOP_GRACEFUL:
    case CORE_K_STOP_FORCED:
        return e->out == 2u || (e->out == 1u && e->running <= 1u);
    default:
        return e->out == 1u || e->out == 2u;
    }
}

static void fwd_done(cx_t *c, const core_act_entry_t *a, uint32_t result, uint32_t cause)
{
    core_jrec_t *d = cx_j(c, CORE_J_DONE, a->kind);
    d->kind = a->kind;
    d->aid = a->aid;
    d->result = result;
    d->cause = cause;
}

static void await_done(cx_t *c)
{
    core_state_t *s = c->s;
    s->awaiting = 1;
    s->awaited_rec = c->j[c->nj - 1].j.rec;
    s->awaited_deadline_us = c->now + cx_ms(s->cfg.journal_timeout_ms);
    s->phase = CORE_PH_DONE_WAIT;
}

static void fwd_complete(cx_t *c, core_act_entry_t *a, const core_event_t *e)
{
    core_state_t *s = c->s;
    switch (a->kind) {
    case CORE_K_REMOVE_PREVIOUS: /* T-48 */
        fwd_done(c, a, e->out == 1u ? CORE_RES_OK : CORE_RES_FAILED, e->out == 1u ? CORE_CAUSE_NONE : CORE_CAUSE_ERROR);
        if (e->out != 1u)
            cx_note(c, CORE_N_REMOVE_PREVIOUS_FAILED, a->aid);
        return;
    case CORE_K_ROUTE_SWITCH:
        if (cx_mode_class(s, e->mode, e->mode_seq, c->now, c->now) == CX_NO_NOTE)
            cx_mode_set(s, e->mode, e->mode_seq, c->now); /* the post-switch re-read (§9.3) */
        if (e->out == 1u && e->backend == CORE_BACKEND_CAND) {
            s->switch_done = 1;
            fwd_done(c, a, CORE_RES_OK, CORE_CAUSE_NONE);
            if (e->mode_seq != s->seq_pre && !cx_mode_value_allowed(s, e->mode)) { /* T-36 */
                cx_rb_enter(c, CORE_R_MODE_CHANGED_AT_SWITCH, CORE_WHAT_NONE, 0, CORE_NONE, e->mode, e->mode_seq, 0);
                return;
            }
            await_done(c); /* T-34 */
        } else { /* T-37 */
            uint32_t cause = e->out == 1u ? CORE_CAUSE_MISMATCH : CORE_CAUSE_ERROR;
            core_jrec_t *h;
            fwd_done(c, a, CORE_RES_FAILED, cause);
            h = cx_j(c, CORE_J_HOLD, CORE_H_ROUTE_SWITCH_FAILED);
            h->reason = cause == CORE_CAUSE_MISMATCH ? CORE_R_MISMATCH : CORE_R_ERROR;
            rollback_kind(c, CORE_R_ROUTE_SWITCH_FAILED, a->kind, a->aid);
        }
        return;
    default: { /* import, stage, start: T-14 / T-18 */
        uint32_t ok = e->out == 1u && (a->kind != CORE_K_START || e->running == 1u);
        if (ok) {
            fwd_done(c, a, CORE_RES_OK, CORE_CAUSE_NONE);
            await_done(c);
        } else {
            uint32_t crash = a->kind == CORE_K_START && e->out == 1u;
            uint32_t reason = crash ? CORE_R_CANDIDATE_CRASH
                              : a->kind == CORE_K_IMPORT ? CORE_R_IMPORT_FAILED
                              : a->kind == CORE_K_STAGE ? CORE_R_STAGE_FAILED
                                                        : CORE_R_START_FAILED;
            fwd_done(c, a, CORE_RES_FAILED, crash ? CORE_CAUSE_CANDIDATE_CRASH : CORE_CAUSE_ERROR);
            rollback_kind(c, reason, a->kind, a->aid);
        }
        return;
    }
    }
}

static void on_cmp(cx_t *c, const core_event_t *e)
{
    core_state_t *s = c->s;
    core_act_entry_t *a = cx_act_find(s, e->aid);
    if (e->txid != s->txid || !a || !a->issued || a->kind != e->kind) {
        cx_ignore(c, CORE_N_UNKNOWN_COMPLETION, e->aid);
        return;
    }
    if (!out_valid(e)) {
        cx_ignore(c, CORE_N_INVALID_COMPLETION, e->aid);
        return;
    }
    if (cx_terminal(s->state) && !(a->kind == CORE_K_REMOVE_PREVIOUS && a->status == CORE_AS_OUTSTANDING)) {
        cx_ignore(c, CORE_N_LATE_COMPLETION, e->aid);
        return;
    }
    if (a->status == CORE_AS_ABANDONED || (a->status == CORE_AS_RESOLVED && a->resolution == CORE_ARES_TIMEOUT)) {
        cx_ignore(c, CORE_N_OBSOLETE_COMPLETION, e->aid);
        return;
    }
    if (a->status == CORE_AS_RESOLVED) {
        int same = a->out == e->out && a->backend == e->backend && a->running == e->running && a->mode == e->mode &&
                   a->mode_seq == e->mode_seq;
        cx_ignore(c, same ? CORE_N_DUPLICATE_COMPLETION : CORE_N_CONFLICTING_COMPLETION, e->aid);
        return;
    }
    a->status = CORE_AS_RESOLVED;
    a->resolution = CORE_ARES_COMPLETION;
    a->out = e->out;
    a->backend = e->backend;
    a->running = e->running;
    a->mode = e->mode;
    a->mode_seq = e->mode_seq;
    if (a->kind <= CORE_K_REMOVE_PREVIOUS)
        fwd_complete(c, a, e);
    else
        cx_rb_complete(c, a, e);
}

/* ---------------------------------------------------------------- other events */

static void on_start(cx_t *c, const core_event_t *e)
{
    core_state_t *s = c->s;
    core_jrec_t *d;
    if (s->state != CORE_IDLE) {
        cx_ignore(c, CORE_N_BUSY, 0);
        return;
    }
    if (!core_manifest_valid(s, &e->manifest)) {
        cx_note(c, CORE_N_INVALID_MANIFEST, 0); /* T-02 */
        return;
    }
    s->man = e->manifest; /* T-01 */
    d = decision(c, CORE_D_UPDATE_REQUEST);
    d->u1 = s->man.update_id;
    d->u2 = s->man.version_from;
    d->u3 = s->man.version_to;
    s->t_check_us = c->now;
    s->phase = CORE_PH_CHECK_AWAIT;
    cx_trans(c, CORE_CHECK);
}

static void on_check(cx_t *c, const core_event_t *e)
{
    core_state_t *s = c->s;
    if (s->state != CORE_CHECK || s->phase != CORE_PH_CHECK_AWAIT) {
        cx_ignore(c, CORE_N_UNEXPECTED_EVENT, 0);
        return;
    }
    if (cx_mode_class(s, e->mode, e->mode_seq, e->ts_us, c->now) == CX_NO_NOTE)
        cx_mode_set(s, e->mode, e->mode_seq, e->ts_us);
    if (e->target_ok != 1u)
        reject(c, CORE_R_TARGET_MISMATCH); /* T-04 */
    else if (e->version_ok != 1u)
        reject(c, CORE_R_RUNNING_VERSION_MISMATCH);
    else if (e->digest_ok != 1u)
        reject(c, CORE_R_DIGEST_MISMATCH);
    else if (cx_mode_usable(s, c->now))
        check_passed(c); /* T-03 */
    else {
        hold_mode(c, CORE_H_PRECONDITION); /* T-05 */
        s->phase = CORE_PH_CHECK_HOLD;
    }
}

static void on_mode(cx_t *c, const core_event_t *e)
{
    core_state_t *s = c->s;
    uint32_t k;
    if (s->state == CORE_ROLLBACK || cx_terminal(s->state)) {
        cx_ignore_silent(c);
        return;
    }
    k = cx_mode_class(s, e->mode, e->mode_seq, e->ts_us, c->now);
    if (k != CX_NO_NOTE)
        cx_ignore(c, k, e->mode_seq);
    else
        cx_mode_set(s, e->mode, e->mode_seq, e->ts_us);
}

static void on_cunav(cx_t *c)
{
    core_state_t *s = c->s;
    if (cx_terminal(s->state))
        cx_ignore(c, CORE_N_UNEXPECTED_EVENT, 0);
    else if (s->containment_unavailable)
        cx_ignore(c, CORE_N_DUPLICATE_EVENT, 0);
    else {
        cx_note(c, CORE_N_CONTAINMENT_UNAVAILABLE, 0); /* T-64 */
        s->containment_unavailable = 1;
    }
}

/* T-29: VALIDATE hold_since and WATCH cpass_since are reset by any non-PASS member */
static void hold_reset(cx_t *c)
{
    core_state_t *s = c->s;
    if (s->state == CORE_VALIDATE && core_set_status(s, CORE_SET_P, c->now) != CORE_PASS)
        s->hold_set = 0;
    else if (s->state == CORE_WATCH && core_set_status(s, CORE_SET_C, c->now) != CORE_PASS)
        s->cpass_set = 0;
}

/* ---------------------------------------------------------------- the step (§7.1) */

static void sort_effects(cx_t *c)
{
    uint32_t i, j;
    for (i = 1; i < c->neff; i++)
        for (j = i; j > 0 && c->eff[j - 1].eff.kind > c->eff[j].eff.kind; j--) {
            core_action_t t = c->eff[j];
            c->eff[j] = c->eff[j - 1];
            c->eff[j - 1] = t;
        }
}

int core_step(core_state_t *st, const core_event_t *ev, int64_t now_us, core_output_t *out)
{
    core_state_t w;
    cx_t c;
    uint32_t i, n = 0;
    if (!st || !ev || !out)
        return CORE_E_ARG;
    w = *st;
    {
        cx_t z = {0};
        c = z;
    }
    c.s = &w;
    c.now = now_us;
    w.step_count++;
    if (now_us > CORE_NOW_MAX_US) {
        cx_ignore(&c, CORE_N_NOW_OUT_OF_RANGE, 0);
    } else if (now_us < w.last_now_us) {
        cx_ignore(&c, CORE_N_OUT_OF_ORDER_TIME, 0);
    } else {
        w.last_now_us = now_us;
        hold_reset(&c);
        switch (ev->type) {
        case CORE_EV_START: on_start(&c, ev); break;
        case CORE_EV_CHECK: on_check(&c, ev); break;
        case CORE_EV_CMP: on_cmp(&c, ev); break;
        case CORE_EV_JD: on_jd(&c, ev->rec); break;
        case CORE_EV_JF: on_jf(&c, ev->rec); break;
        case CORE_EV_SMP: cx_on_sample(&c, ev); break;
        case CORE_EV_MODE: on_mode(&c, ev); break;
        case CORE_EV_TICK: on_tick(&c); break;
        case CORE_EV_CUNAV: on_cunav(&c); break;
        default: cx_ignore(&c, CORE_N_UNEXPECTED_EVENT, 0); break;
        }
        hold_reset(&c);
    }
    /* emit (§7.3): J records, effects by kind, the ignored NOTE, reports; capacity (T-66) */
    sort_effects(&c);
    if (c.nj + c.neff + c.ign + c.nrep > w.cfg.act_cap)
        c.overflow = 1;
    if (c.overflow) {
        out->n_trans = 0;
        out->n_act = 0;
        return CORE_E_CAPACITY;
    }
    for (i = 0; i < c.nj; i++)
        out->act[n++] = c.j[i];
    for (i = 0; i < c.neff; i++)
        out->act[n++] = c.eff[i];
    if (c.ign) {
        core_action_t z = {0};
        z.cls = CORE_ACT_J;
        z.j.rec = w.next_rec++;
        z.j.txid = w.txid;
        z.j.type = CORE_J_NOTE;
        z.j.name = c.ign_name;
        z.j.ref = c.ign_ref;
        z.j.fn = CORE_NONE;
        out->act[n++] = z;
    }
    for (i = 0; i < c.nrep; i++)
        out->act[n++] = c.rep[i];
    out->n_act = n;
    out->n_trans = c.ntrans;
    for (i = 0; i < c.ntrans; i++)
        out->trans[i] = c.trans[i];
    *st = w;
    return CORE_OK;
}

/* §7.5 canonical order of events with the same now */
static uint32_t canon_rank(uint32_t type)
{
    switch (type) {
    case CORE_EV_JD:
    case CORE_EV_JF: return 1;
    case CORE_EV_CMP: return 2;
    case CORE_EV_CHECK: return 3;
    case CORE_EV_CUNAV: return 4;
    case CORE_EV_SMP: return 5;
    case CORE_EV_MODE: return 6;
    case CORE_EV_TICK: return 7;
    case CORE_EV_START: return 8;
    default: return 9;
    }
}

static int cmp_u(uint32_t a, uint32_t b) { return a < b ? -1 : a > b ? 1 : 0; }

int core_event_canon_cmp(const core_event_t *a, const core_event_t *b)
{
    uint32_t ra, rb;
    int r;
    if (!a || !b)
        return 0;
    ra = canon_rank(a->type);
    rb = canon_rank(b->type);
    if (ra != rb)
        return cmp_u(ra, rb);
    switch (ra) {
    case 1:
        r = cmp_u(a->rec, b->rec);
        return r ? r : cmp_u(a->type == CORE_EV_JD ? 0u : 1u, b->type == CORE_EV_JD ? 0u : 1u);
    case 2: return cmp_u(a->aid, b->aid);
    case 5:
        r = cmp_u(a->sig, b->sig);
        return r ? r : cmp_u(a->fn, b->fn);
    case 6: return cmp_u(a->mode_seq, b->mode_seq);
    default: return 0;
    }
}
