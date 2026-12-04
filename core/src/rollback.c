/* core/src/rollback.c: rollback entry, progress and the terminal decision (SPEC §8, T-49 … T-56, Appendix A). */
#include "core_int.h"

uint32_t cx_left(const core_state_t *s)
{
    return (s->import_attempted ? CORE_LEFT_IMAGE : 0u) | (s->stage_attempted ? CORE_LEFT_CONTAINER : 0u);
}

/* T-49 (§8.1): act first, statuses from the history flags, evaluated once */
void cx_rb_enter(cx_t *c, uint32_t reason, uint32_t what_cls, uint32_t what, uint32_t fn, int64_t m1, int64_t m2,
                 int64_t m3)
{
    core_state_t *s = c->s;
    core_jrec_t *d;
    uint32_t i;
    for (i = 0; i < s->n_actions && i < CORE_ACTION_MAX; i++) /* abandon the forward action, issued or not */
        if (s->actions[i].status == CORE_AS_OUTSTANDING)
            s->actions[i].status = CORE_AS_ABANDONED;
    s->awaiting = 0;
    s->pre_hold = 0;
    s->rb_reason = reason;
    s->rb_contain = !s->start_attempted ? CORE_CT_NOT_NEEDED
                    : s->containment_unavailable ? CORE_CT_UNAVAILABLE : CORE_CT_PENDING;
    s->rb_route = s->route_switch_attempted ? CORE_RT_PENDING : CORE_RT_NOT_NEEDED;
    s->rb_stop = s->start_attempted ? CORE_SP_PENDING : CORE_SP_NOT_NEEDED;
    s->rb_contain_cause = s->rb_route_cause = s->rb_stop_cause = CORE_CAUSE_NONE;
    cx_trans(c, CORE_ROLLBACK);
    s->phase = CORE_PH_NONE;
    d = cx_j(c, CORE_J_DECISION, CORE_D_ROLLBACK);
    d->reason = reason;
    d->what_cls = what_cls;
    d->what = what;
    d->fn = fn;
    d->m1 = m1;
    d->m2 = m2;
    d->m3 = m3;
    d->contain = s->rb_contain;
    d->route = s->rb_route;
    d->stop = s->rb_stop;
    if (s->rb_contain == CORE_CT_PENDING)
        s->rb_contain_aid = cx_issue(c, CORE_K_CONTAIN, 0)->aid;
    if (s->rb_route == CORE_RT_PENDING)
        s->rb_route_aid = cx_issue(c, CORE_K_ROUTE_RESTORE, 0)->aid;
    if (s->rb_stop == CORE_SP_PENDING)
        s->rb_graceful_aid = cx_issue(c, CORE_K_STOP_GRACEFUL, 0)->aid;
    c->ended = 1;
    cx_rb_terminal_check(c);
}

static void done_rec(cx_t *c, const core_act_entry_t *a, uint32_t result, uint32_t cause)
{
    core_jrec_t *d = cx_j(c, CORE_J_DONE, a->kind);
    d->kind = a->kind;
    d->aid = a->aid;
    d->result = result;
    d->cause = cause;
}

static void escalate(cx_t *c)
{
    core_state_t *s = c->s;
    s->rb_stop = CORE_SP_FORCED_PENDING;
    s->rb_forced_aid = cx_issue(c, CORE_K_STOP_FORCED, 0)->aid;
}

/* T-50 … T-54: a processed rollback completion (§8.2); the entry is already marked resolved */
void cx_rb_complete(cx_t *c, core_act_entry_t *a, const core_event_t *e)
{
    core_state_t *s = c->s;
    switch (a->kind) {
    case CORE_K_CONTAIN:
        if (e->out == 1u) {
            s->rb_contain = CORE_CT_DONE;
            done_rec(c, a, CORE_RES_OK, CORE_CAUSE_NONE);
        } else if (e->out == 3u) {
            s->rb_contain = CORE_CT_UNAVAILABLE;
            done_rec(c, a, CORE_RES_UNAVAILABLE, CORE_CAUSE_NONE);
        } else {
            s->rb_contain = CORE_CT_FAILED;
            s->rb_contain_cause = e->out == 4u ? CORE_CAUSE_MISMATCH : CORE_CAUSE_ERROR;
            done_rec(c, a, CORE_RES_FAILED, s->rb_contain_cause);
        }
        break;
    case CORE_K_ROUTE_RESTORE:
        if (e->out == 1u && e->backend == CORE_BACKEND_PREV) {
            s->rb_route = CORE_RT_RESTORED;
            done_rec(c, a, CORE_RES_OK, CORE_CAUSE_NONE);
        } else {
            s->rb_route = CORE_RT_FAILED;
            s->rb_route_cause = e->out == 1u ? CORE_CAUSE_MISMATCH : CORE_CAUSE_ERROR;
            done_rec(c, a, CORE_RES_FAILED, s->rb_route_cause);
        }
        break;
    case CORE_K_STOP_GRACEFUL:
        if (e->out == 1u && e->running == 0u) {
            s->rb_stop = CORE_SP_GRACEFUL_DONE;
            done_rec(c, a, CORE_RES_OK, CORE_CAUSE_NONE);
        } else {
            done_rec(c, a, CORE_RES_FAILED, e->out == 1u ? CORE_CAUSE_MISMATCH : CORE_CAUSE_ERROR);
            escalate(c);
        }
        break;
    default: /* stop_forced */
        if (e->out == 1u && e->running == 0u) {
            s->rb_stop = CORE_SP_DONE;
            done_rec(c, a, CORE_RES_OK, CORE_CAUSE_NONE);
        } else {
            s->rb_stop = CORE_SP_FAILED;
            s->rb_stop_cause = e->out == 1u ? CORE_CAUSE_MISMATCH : CORE_CAUSE_ERROR;
            done_rec(c, a, CORE_RES_FAILED, s->rb_stop_cause);
        }
        break;
    }
    cx_rb_terminal_check(c);
}

/* a rollback item reached its deadline (TICK, §8.2) */
void cx_rb_timeout(cx_t *c, core_act_entry_t *a)
{
    core_state_t *s = c->s;
    a->status = CORE_AS_RESOLVED;
    a->resolution = CORE_ARES_TIMEOUT;
    done_rec(c, a, CORE_RES_TIMEOUT, CORE_CAUSE_TIMEOUT);
    switch (a->kind) {
    case CORE_K_CONTAIN:
        s->rb_contain = CORE_CT_TIMEOUT;
        s->rb_contain_cause = CORE_CAUSE_TIMEOUT;
        break;
    case CORE_K_ROUTE_RESTORE:
        s->rb_route = CORE_RT_TIMEOUT;
        s->rb_route_cause = CORE_CAUSE_TIMEOUT;
        break;
    case CORE_K_STOP_GRACEFUL:
        escalate(c);
        break;
    default:
        s->rb_stop = CORE_SP_TIMEOUT;
        s->rb_stop_cause = CORE_CAUSE_TIMEOUT;
        break;
    }
}

core_rb_outcome_t core_rollback_outcome(uint32_t contain, uint32_t route, uint32_t route_cause, uint32_t stop,
                                        uint32_t stop_cause)
{
    core_rb_outcome_t r;
    (void)contain; /* containment never decides the outcome (§8.3) */
    r.route_short = route == CORE_RT_TIMEOUT ? CORE_CAUSE_TIMEOUT
                    : route == CORE_RT_FAILED ? (route_cause == CORE_CAUSE_MISMATCH ? CORE_CAUSE_MISMATCH
                                                                                     : CORE_CAUSE_ERROR)
                    : CORE_CAUSE_NONE;
    r.stop_short = stop == CORE_SP_TIMEOUT ? CORE_CAUSE_TIMEOUT
                   : stop == CORE_SP_FAILED ? (stop_cause == CORE_CAUSE_MISMATCH ? CORE_CAUSE_MISMATCH
                                                                                 : CORE_CAUSE_ERROR)
                   : CORE_CAUSE_NONE;
    r.outcome = (route == CORE_RT_RESTORED || route == CORE_RT_NOT_NEEDED) &&
                        (stop == CORE_SP_GRACEFUL_DONE || stop == CORE_SP_DONE || stop == CORE_SP_NOT_NEEDED)
                    ? CORE_ROLLED_BACK
                    : CORE_ATTENTION;
    return r;
}

/* T-55 / T-56: only when every applicable item is resolved (§8.3) */
void cx_rb_terminal_check(cx_t *c)
{
    core_state_t *s = c->s;
    core_rb_outcome_t o;
    core_jrec_t *d;
    if (s->state != CORE_ROLLBACK || s->rb_contain == CORE_CT_PENDING || s->rb_route == CORE_RT_PENDING ||
        s->rb_stop == CORE_SP_PENDING || s->rb_stop == CORE_SP_FORCED_PENDING)
        return;
    o = core_rollback_outcome(s->rb_contain, s->rb_route, s->rb_route_cause, s->rb_stop, s->rb_stop_cause);
    if (s->rb_contain == CORE_CT_UNAVAILABLE || s->rb_contain == CORE_CT_FAILED || s->rb_contain == CORE_CT_TIMEOUT)
        cx_note(c, CORE_N_CONTAINMENT_NOT_EFFECTIVE, 0);
    d = cx_j(c, CORE_J_DECISION, CORE_D_TERMINAL);
    d->outcome = o.outcome;
    d->contain = s->rb_contain;
    d->route = s->rb_route;
    d->stop = s->rb_stop;
    d->route_short = o.route_short;
    d->stop_short = o.stop_short;
    d->left = cx_left(s);
    d->ignored = s->ignored_events;
    d->suppressed = s->ignored_suppressed;
    s->term_rec = d->rec;
    s->term_emit_us = c->now;
    s->term_what = o.outcome == CORE_ROLLED_BACK ? CORE_REP_ROLLED_BACK : CORE_REP_ATTENTION;
    cx_trans(c, o.outcome);
    c->ended = 1;
}
