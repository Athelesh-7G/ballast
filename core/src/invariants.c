/* core/src/invariants.c: BI-1 … BI-13 as classified in SPEC §13 and docs/INVARIANTS.md. Three-valued:
 * PASS, FAIL, NOT_EVALUABLE (with a reason). A NOT_EVALUABLE result is never counted as a pass; the summary is
 * complete only when nothing is NOT_EVALUABLE, so it is never complete (BI-9, BI-10, BI-12; BI-7 outside a recovery
 * step, C-11). */
#include "core_int.h"

static const char *const CLASS_NAMES[14] = {"?",
                                            "CORE-EXECUTABLE", "CORE-EXECUTABLE", "CORE-EXECUTABLE", "CORE-EXECUTABLE",
                                            "CORE-EXECUTABLE", "CORE-EXECUTABLE", "CORE-EXECUTABLE", "CORE-EXECUTABLE",
                                            "EXTERNAL",        "EXTERNAL",        "CORE-EXECUTABLE", "EXTERNAL",
                                            "CORE-EXECUTABLE"};

const char *core_invariant_class(uint32_t bi) { return bi >= 1u && bi <= 13u ? CLASS_NAMES[bi] : "?"; }

static uint32_t res(uint32_t v, uint32_t r, uint32_t *reason)
{
    if (reason)
        *reason = r;
    return v;
}

static int has_step(const core_snapshot_t *s)
{
    return s && s->before && s->after && s->event && s->output;
}

static const core_jrec_t *find_j(const core_output_t *o, uint32_t type, uint32_t name)
{
    uint32_t i;
    for (i = 0; i < o->n_act && i < CORE_ACT_CAP_MAX; i++)
        if (o->act[i].cls == CORE_ACT_J && o->act[i].j.type == type && o->act[i].j.name == name)
            return &o->act[i].j;
    return NULL;
}

static int has_eff(const core_output_t *o, uint32_t kind)
{
    uint32_t i;
    for (i = 0; i < o->n_act && i < CORE_ACT_CAP_MAX; i++)
        if (o->act[i].cls == CORE_ACT_EFF && o->act[i].eff.kind == kind)
            return 1;
    return 0;
}

/* BI-1: at most one authoritative; exactly one unless closed; a drain within its limit */
static uint32_t bi1(const core_snapshot_t *s, uint32_t *r)
{
    const core_world_t *w = s ? s->world : NULL;
    if (!w || !w->present)
        return res(CORE_INV_NOT_EVALUABLE, CORE_IR_NO_WORLD, r);
    if (w->authoritative_prev + w->authoritative_cand > 1u)
        return res(CORE_INV_FAIL, CORE_IR_TWO_AUTHORITATIVE, r);
    if (w->authoritative_prev + w->authoritative_cand == 0u && !w->proxy_closed)
        return res(CORE_INV_FAIL, CORE_IR_NONE_AUTHORITATIVE, r);
    if (w->old_backend_open_connections > 0u && w->drain_elapsed_us > w->drain_limit_us)
        return res(CORE_INV_FAIL, CORE_IR_DRAIN_EXCEEDED, r);
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

/* BI-2: a promotion has every member of P PASS at now and a satisfied hold-down */
static uint32_t bi2(const core_snapshot_t *s, uint32_t *r)
{
    const core_state_t *a = s->after;
    if (!find_j(s->output, CORE_J_DECISION, CORE_D_PROMOTE))
        return res(CORE_INV_PASS, CORE_IR_OK, r);
    if (core_set_status(a, CORE_SET_P, s->now_us) != CORE_PASS)
        return res(CORE_INV_FAIL, CORE_IR_PROMOTE_NOT_ALL_PASS, r);
    if (s->now_us - a->promote_hold_since_us < cx_s(a->man.hold_down_s))
        return res(CORE_INV_FAIL, CORE_IR_PROMOTE_HOLD_SHORT, r);
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

/* BI-3: UNKNOWN before and PASS after only through a sample of that signal */
static uint32_t bi3(const core_snapshot_t *s, uint32_t *r)
{
    const core_state_t *b = s->before, *a = s->after;
    const core_event_t *e = s->event;
    uint32_t i, n = a->nfn < CORE_FN_MAX ? a->nfn : CORE_FN_MAX;
    for (i = 0; i < CORE_NSIG_CAND + n; i++) {
        uint32_t sig = i < CORE_NSIG_CAND ? i : CORE_SIG_FN, fn = i < CORE_NSIG_CAND ? 0u : i - CORE_NSIG_CAND;
        const core_sig_t *gb = cx_sig_c(b, sig, fn), *ga = cx_sig_c(a, sig, fn);
        if (!gb || !ga || !gb->subscribed || !ga->subscribed)
            continue;
        if (core_signal_status(b, sig, fn, s->now_us, NULL) == CORE_UNKNOWN &&
            core_signal_status(a, sig, fn, s->now_us, NULL) == CORE_PASS &&
            !(e->type == CORE_EV_SMP && e->sig == sig && (sig != CORE_SIG_FN || e->fn == fn)))
            return res(CORE_INV_FAIL, CORE_IR_UNKNOWN_TO_PASS_WITHOUT_SAMPLE, r);
    }
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

/* BI-4: remove_previous only in COMMITTED with the commit record durable */
static uint32_t bi4(const core_snapshot_t *s, uint32_t *r)
{
    const core_state_t *a = s->after;
    if (!has_eff(s->output, CORE_K_REMOVE_PREVIOUS))
        return res(CORE_INV_PASS, CORE_IR_OK, r);
    if (a->state != CORE_COMMITTED || a->term_what != CORE_REP_COMMITTED || a->term_rec == 0u ||
        a->durable_upto < a->term_rec)
        return res(CORE_INV_FAIL, CORE_IR_REMOVE_BEFORE_COMMIT_DURABLE, r);
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

/* BI-5: DONE route_switch ok only from a processed CAND confirmation; the promotion report only when durable */
static uint32_t bi5(const core_snapshot_t *s, uint32_t *r)
{
    const core_output_t *o = s->output;
    const core_event_t *e = s->event;
    uint32_t i;
    for (i = 0; i < o->n_act && i < CORE_ACT_CAP_MAX; i++) {
        const core_action_t *x = &o->act[i];
        if (x->cls == CORE_ACT_J && x->j.type == CORE_J_DONE && x->j.kind == CORE_K_ROUTE_SWITCH &&
            x->j.result == CORE_RES_OK) {
            const core_act_entry_t *ab = cx_act_find_c(s->before, x->j.aid);
            if (e->type != CORE_EV_CMP || e->kind != CORE_K_ROUTE_SWITCH || e->aid != x->j.aid || e->out != 1u ||
                e->backend != CORE_BACKEND_CAND || !ab || !ab->issued || ab->status != CORE_AS_OUTSTANDING)
                return res(CORE_INV_FAIL, CORE_IR_SWITCH_OK_WITHOUT_CONFIRMATION, r);
        }
        if (x->cls == CORE_ACT_REPORT && x->rep.what == CORE_REP_PROMOTION_SUCCESSFUL &&
            s->after->durable_upto < x->rep.rec)
            return res(CORE_INV_FAIL, CORE_IR_PROMOTION_REPORTED_UNDURABLE, r);
    }
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

/* BI-6: every report is of a durable record and the journal is not broken */
static uint32_t bi6(const core_snapshot_t *s, uint32_t *r)
{
    const core_output_t *o = s->output;
    uint32_t i;
    for (i = 0; i < o->n_act && i < CORE_ACT_CAP_MAX; i++)
        if (o->act[i].cls == CORE_ACT_REPORT &&
            (s->after->durable_upto < o->act[i].rep.rec || s->after->journal_broken))
            return res(CORE_INV_FAIL, CORE_IR_REPORT_UNDURABLE, r);
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

/* BI-8: a failed or uncertain step never promotes or commits */
static uint32_t bi8(const core_snapshot_t *s, uint32_t *r)
{
    const core_state_t *b = s->before, *a = s->after;
    const core_event_t *e = s->event;
    const core_output_t *o = s->output;
    uint32_t i;
    int trig = 0;
    for (i = 0; i < o->n_act && i < CORE_ACT_CAP_MAX; i++) {
        const core_action_t *x = &o->act[i];
        if (x->cls == CORE_ACT_J && x->j.type == CORE_J_DONE && x->j.kind <= CORE_K_REMOVE_PREVIOUS &&
            x->j.result != CORE_RES_OK)
            trig = 1; /* a failed or timed-out forward action */
        if (x->cls == CORE_ACT_J && x->j.type == CORE_J_DONE && x->j.result == CORE_RES_TIMEOUT &&
            e->type == CORE_EV_TICK)
            trig = 1; /* a TICK that resolved a timeout */
    }
    if (e->type == CORE_EV_JF && a->journal_broken && !b->journal_broken)
        trig = 1;
    if (b->state == CORE_VALIDATE && core_set_status(b, CORE_SET_P, s->now_us) != CORE_PASS)
        trig = 1;
    if (!trig)
        return res(CORE_INV_PASS, CORE_IR_OK, r);
    if (find_j(o, CORE_J_DECISION, CORE_D_PROMOTE) || find_j(o, CORE_J_DECISION, CORE_D_COMMIT) ||
        (a->state != b->state &&
         (a->state == CORE_PROMOTE || a->state == CORE_WATCH || a->state == CORE_COMMITTED)))
        return res(CORE_INV_FAIL, CORE_IR_FAILED_TRANSITION_ADVANCED, r);
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

/* BI-11 item check (Q-44): a shortfall item whose cause is TIMEOUT or ERROR is UNCONFIRMED (no observation, SPEC
 * §5.3, §8.3): returns 2. Otherwise the item is CONFIRMED: none (cause NONE) claims no leftover, MISMATCH claims the
 * observed leftover; returns 0 when the world agrees (soundness and completeness), 1 when it contradicts it. */
static uint32_t bi11_item(uint32_t short_cause, int leftover)
{
    if (short_cause == CORE_CAUSE_TIMEOUT || short_cause == CORE_CAUSE_ERROR)
        return 2u;
    return (short_cause != CORE_CAUSE_NONE) == (leftover != 0) ? 0u : 1u;
}
/* BI-11: the terminal outcome matches the observed world (rev 3 R6; observation-based, Q-44, Q-46): ROLLED_BACK
 * needs the world fully restored; ATTENTION: every CONFIRMED item matches the world (a contradicted or omitted item
 * is FAIL), and any UNCONFIRMED item gives PASS_WITH_UNKNOWN (never PASS) */
static uint32_t bi11(const core_snapshot_t *s, uint32_t *r)
{
    const core_world_t *w = s ? s->world : NULL;
    const core_state_t *a;
    if (!w || !w->present)
        return res(CORE_INV_NOT_EVALUABLE, CORE_IR_NO_WORLD, r);
    if (!s->after)
        return res(CORE_INV_NOT_EVALUABLE, CORE_IR_NO_STEP, r);
    a = s->after;
    if (a->state == CORE_ROLLED_BACK) {
        if (w->authoritative_prev != 1u || w->authoritative_cand != 0u || w->candidate_running != 0u)
            return res(CORE_INV_FAIL, CORE_IR_ROLLED_BACK_WORLD_MISMATCH, r);
    } else if (a->state == CORE_ATTENTION) {
        core_rb_outcome_t o =
            core_rollback_outcome(a->rb_contain, a->rb_route, a->rb_route_cause, a->rb_stop, a->rb_stop_cause);
        uint32_t ri = bi11_item(o.route_short, w->authoritative_prev != 1u);
        uint32_t si = bi11_item(o.stop_short, w->candidate_running == 1u);
        if (ri == 1u || si == 1u)
            return res(CORE_INV_FAIL, CORE_IR_ATTENTION_SHORTFALL_MISMATCH, r);
        if (ri == 2u || si == 2u)
            return res(CORE_INV_PASS_WITH_UNKNOWN, CORE_IR_UNCONFIRMED_ITEM, r);
    }
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

/* BI-13: no import, stage or start effect unless CHECK passed for this transaction and its record exists */
static uint32_t bi13(const core_snapshot_t *s, uint32_t *r)
{
    const core_state_t *a = s->after;
    const core_output_t *o = s->output;
    uint32_t i;
    for (i = 0; i < o->n_act && i < CORE_ACT_CAP_MAX; i++) {
        const core_action_t *x = &o->act[i];
        if (x->cls == CORE_ACT_EFF && x->eff.kind <= CORE_K_START &&
            (!a->check_passed || a->check_passed_rec == 0u || a->check_passed_rec >= a->next_rec ||
             x->eff.txid != a->txid))
            return res(CORE_INV_FAIL, CORE_IR_EFFECT_WITHOUT_CHECK, r);
    }
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

/* BI-7 (C-11, restated in C-16; SPEC §13, §12.8 RV): on a recovery snapshot, part (1): a recovery in progress writes no
 * NOTE recovery and no DECISION rollback (RECOVERY_NOT_IDEMPOTENT, checked first); the output is exactly empty (RV-2),
 * the RV-4 sequence (no recovery in progress) or the RV-10 re-issue set (recovery in progress), with the state after
 * that it implies. Part (2), convergence over crash points, is a property over executions (P-7, the comparison). */
static int j_is(const core_action_t *a, uint32_t type, uint32_t name, uint32_t rec, uint32_t txid)
{
    return a->cls == CORE_ACT_J && a->j.type == type && a->j.name == name && a->j.rec == rec && a->j.txid == txid;
}
static int eff_is(const core_action_t *a, uint32_t kind, uint32_t aid, uint32_t txid)
{
    return a->cls == CORE_ACT_EFF && a->eff.kind == kind && a->eff.aid == aid && a->eff.txid == txid;
}
/* RV-10 (C-16): the expected item statuses from the journal's rollback-kind DONEs, then the exact output */
static uint32_t bi7_resume(const core_snapshot_t *s, const core_recovery_in_t *in, uint32_t start, uint32_t sw,
                           uint32_t *r)
{
    const core_output_t *o = s->output;
    const core_rb_done_t *rr = &in->route_restore, *sg = &in->stop_graceful, *sf = &in->stop_forced;
    uint32_t route = CORE_RT_NOT_NEEDED, rcause = CORE_CAUSE_NONE, stop = CORE_SP_NOT_NEEDED, scause = CORE_CAUSE_NONE;
    uint32_t kinds[3], n = 0, i, aid = in->max_aid + 1u, tx = in->txid;
    if (sw)
        route = !rr->present ? CORE_RT_PENDING
                : rr->result == CORE_RES_OK ? CORE_RT_RESTORED
                : rr->result == CORE_RES_TIMEOUT ? CORE_RT_TIMEOUT : CORE_RT_FAILED;
    if (sw && rr->present && rr->result != CORE_RES_OK)
        rcause = rr->cause;
    if (start) {
        if (sf->present) {
            stop = sf->result == CORE_RES_OK ? CORE_SP_DONE
                   : sf->result == CORE_RES_TIMEOUT ? CORE_SP_TIMEOUT : CORE_SP_FAILED;
            scause = sf->result == CORE_RES_OK ? CORE_CAUSE_NONE : sf->cause;
        } else
            stop = !sg->present ? CORE_SP_PENDING
                   : sg->result == CORE_RES_OK ? CORE_SP_GRACEFUL_DONE : CORE_SP_FORCED_PENDING;
        kinds[n++] = CORE_K_CONTAIN;
    }
    if (route == CORE_RT_PENDING)
        kinds[n++] = CORE_K_ROUTE_RESTORE;
    if (stop == CORE_SP_PENDING)
        kinds[n++] = CORE_K_STOP_GRACEFUL;
    if (stop == CORE_SP_FORCED_PENDING)
        kinds[n++] = CORE_K_STOP_FORCED;
    if (n == 0u) {
        /* nothing pending: the §8.3 terminal record is the only action */
        core_rb_outcome_t oc = core_rollback_outcome(CORE_CT_NOT_NEEDED, route, rcause, stop, scause);
        const core_jrec_t *d = &o->act[0].j;
        if (o->n_act != 1u || !j_is(&o->act[0], CORE_J_DECISION, CORE_D_TERMINAL, in->last_rec + 1u, tx) ||
            d->outcome != oc.outcome || d->contain != CORE_CT_NOT_NEEDED || d->route != route || d->stop != stop ||
            d->route_short != oc.route_short || d->stop_short != oc.stop_short || s->after->state != oc.outcome)
            return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
        return res(CORE_INV_PASS, CORE_IR_OK, r);
    }
    if (o->n_act != n || s->after->state != CORE_ROLLBACK || s->after->rb_route != route ||
        s->after->rb_stop != stop || s->after->rb_contain != (start ? CORE_CT_PENDING : CORE_CT_NOT_NEEDED))
        return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    for (i = 0; i < n; i++)
        if (!eff_is(&o->act[i], kinds[i], aid + i, tx))
            return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}
static uint32_t bi7(const core_snapshot_t *s, uint32_t *r)
{
    const core_recovery_in_t *in;
    const core_output_t *o;
    uint32_t i, k, start, sw, pend, n_exp, aid, last, tx;
    if (!s || !s->recovery)
        return res(CORE_INV_NOT_EVALUABLE, CORE_IR_NO_RECOVERY, r);
    if (!s->output || !s->after)
        return res(CORE_INV_NOT_EVALUABLE, CORE_IR_NO_STEP, r);
    in = s->recovery;
    o = s->output;
    if (o->n_act > CORE_ACT_CAP_MAX)
        return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    /* RV-2 */
    if (cx_recovery_no_action(in))
        return o->n_act == 0u && s->after->state == CORE_IDLE ? res(CORE_INV_PASS, CORE_IR_OK, r)
                                                             : res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    start = (in->intent_mask >> CORE_K_START) & 1u;
    sw = (in->intent_mask >> CORE_K_ROUTE_SWITCH) & 1u;
    if (in->has_recovery) {
        /* RV-10: idempotence of the records first, then the exact re-issue set */
        for (i = 0; i < o->n_act; i++) {
            const core_action_t *a = &o->act[i];
            if (a->cls == CORE_ACT_J && ((a->j.type == CORE_J_NOTE && a->j.name == CORE_N_RECOVERY) ||
                                         (a->j.type == CORE_J_DECISION && a->j.name == CORE_D_ROLLBACK)))
                return res(CORE_INV_FAIL, CORE_IR_RECOVERY_NOT_IDEMPOTENT, r);
        }
        return bi7_resume(s, in, start, sw, r);
    }
    pend = start | sw;
    n_exp = 2u + (pend ? 0u : 1u) + (start ? 2u : 0u) + sw;
    last = in->last_rec;
    tx = in->txid;
    if (o->n_act != n_exp || s->after->state != (pend ? CORE_ROLLBACK : CORE_ROLLED_BACK))
        return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    if (!j_is(&o->act[0], CORE_J_NOTE, CORE_N_RECOVERY, last + 1u, tx) || o->act[0].j.ref != last)
        return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    {
        const core_jrec_t *d = &o->act[1].j;
        if (!j_is(&o->act[1], CORE_J_DECISION, CORE_D_ROLLBACK, last + 2u, tx) || d->reason != CORE_R_RECOVERY ||
            d->what_cls != CORE_WHAT_NONE || d->fn != CORE_NONE || d->m1 != (int64_t)in->intent_mask ||
            d->m2 != (int64_t)in->max_aid || d->m3 != 0 ||
            d->contain != (start ? CORE_CT_PENDING : CORE_CT_NOT_NEEDED) ||
            d->route != (sw ? CORE_RT_PENDING : CORE_RT_NOT_NEEDED) ||
            d->stop != (start ? CORE_SP_PENDING : CORE_SP_NOT_NEEDED))
            return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    }
    k = 2;
    if (!pend) {
        if (!j_is(&o->act[2], CORE_J_DECISION, CORE_D_TERMINAL, last + 3u, tx) ||
            o->act[2].j.outcome != CORE_ROLLED_BACK)
            return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
        k = 3;
    }
    aid = in->max_aid + 1u;
    if (start && !eff_is(&o->act[k++], CORE_K_CONTAIN, aid++, tx))
        return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    if (sw && !eff_is(&o->act[k++], CORE_K_ROUTE_RESTORE, aid++, tx))
        return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    if (start && !eff_is(&o->act[k++], CORE_K_STOP_GRACEFUL, aid, tx))
        return res(CORE_INV_FAIL, CORE_IR_RECOVERY_MISMATCH, r);
    return res(CORE_INV_PASS, CORE_IR_OK, r);
}

uint32_t core_invariant(uint32_t bi, const core_snapshot_t *s, uint32_t *reason)
{
    switch (bi) {
    case 1: return bi1(s, reason);
    case 7: return bi7(s, reason);
    case 9:
    case 10:
    case 12: return res(CORE_INV_NOT_EVALUABLE, CORE_IR_EXTERNAL, reason);
    case 11: return bi11(s, reason);
    case 2:
    case 3:
    case 4:
    case 5:
    case 6:
    case 8:
    case 13:
        if (!has_step(s))
            return res(CORE_INV_NOT_EVALUABLE, CORE_IR_NO_STEP, reason);
        if ((bi == 2 || bi == 8) && (s->after ? s->after : s->before)->cfg.policy_mode == CORE_POLICY_READINESS_ONLY)
            return res(CORE_INV_NOT_EVALUABLE, CORE_IR_POLICY_READINESS_ONLY, reason); /* D9, Q-37 */
        return bi == 2 ? bi2(s, reason) : bi == 3 ? bi3(s, reason) : bi == 4 ? bi4(s, reason)
               : bi == 5 ? bi5(s, reason) : bi == 6 ? bi6(s, reason) : bi == 8 ? bi8(s, reason) : bi13(s, reason);
    default: return res(CORE_INV_NOT_EVALUABLE, CORE_IR_BAD_ID, reason);
    }
}

void core_invariants_all(const core_snapshot_t *s, core_inv_summary_t *sum)
{
    uint32_t i;
    if (!sum)
        return;
    {
        core_inv_summary_t z = {{0}, {0}, 0, 0, 0, 0, 0, 0};
        *sum = z;
    }
    for (i = 1; i <= 13u; i++) {
        uint32_t r = CORE_IR_OK, v = core_invariant(i, s, &r);
        sum->result[i] = v;
        sum->reason[i] = r;
        if (v == CORE_INV_PASS)
            sum->pass++;
        else if (v == CORE_INV_FAIL)
            sum->fail++;
        else if (v == CORE_INV_PASS_WITH_UNKNOWN)
            sum->pass_with_unknown++;
        else
            sum->not_evaluable++;
    }
    sum->result[0] = CORE_INV_NOT_EVALUABLE;
    sum->reason[0] = CORE_IR_BAD_ID;
    sum->complete = sum->not_evaluable == 0u ? 1u : 0u;
    sum->verified = sum->fail == 0u && sum->complete && sum->pass_with_unknown == 0u ? 1u : 0u;
}
