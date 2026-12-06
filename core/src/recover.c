/* core/src/recover.c: the recovery entry (docs/SPEC.md §12.8 RV-1 … RV-10; Q-39 / DR-C1 option (a) and Q-57 option (b),
 * decided by the project lead 2026-12-06). One atomic step on a fresh core_init state: every non-terminal transaction
 * found in the journal prefix is rolled back toward last-known-good through the §8.1 rollback entry with reason
 * `recovery`; a recovery in progress (crash during recovery) re-issues its unfinished effects without a new record.
 * Pure: the input is the caller's summary of the journal (J-28); no I/O, no clock, no allocation. */
#include "core_int.h"

#define RV_ID_MAX 0xFFFFFFF0u /* RV-8: room for the records and aids of one recovery step */

/* RV-2: no transaction or a terminal record (a completed recovery's included) */
int cx_recovery_no_action(const core_recovery_in_t *in)
{
    return !in->has_tx || in->has_terminal;
}

/* RV-8: a rollback-kind DONE field (C-16) */
static int done_valid(const core_rb_done_t *d)
{
    return d->present <= 1u &&
           (d->result == CORE_RES_OK || d->result == CORE_RES_FAILED || d->result == CORE_RES_TIMEOUT) &&
           (d->cause == CORE_CAUSE_NONE || d->cause == CORE_CAUSE_ERROR || d->cause == CORE_CAUSE_MISMATCH ||
            d->cause == CORE_CAUSE_TIMEOUT);
}

/* RV-10: resume the rollback of a recovery in progress; no NOTE recovery, no DECISION rollback */
static void rb_resume(cx_t *c, const core_recovery_in_t *in)
{
    core_state_t *s = c->s;
    const core_rb_done_t *rr = &in->route_restore, *sg = &in->stop_graceful, *sf = &in->stop_forced;
    s->awaiting = 0;
    s->pre_hold = 0;
    s->rb_reason = CORE_R_RECOVERY;
    s->rb_contain_cause = s->rb_route_cause = s->rb_stop_cause = CORE_CAUSE_NONE;
    s->rb_contain = s->start_attempted ? CORE_CT_PENDING : CORE_CT_NOT_NEEDED; /* always re-applied */
    s->rb_route = CORE_RT_NOT_NEEDED;
    if (s->route_switch_attempted) {
        if (!rr->present)
            s->rb_route = CORE_RT_PENDING;
        else if (rr->result == CORE_RES_OK)
            s->rb_route = CORE_RT_RESTORED;
        else {
            s->rb_route = rr->result == CORE_RES_TIMEOUT ? CORE_RT_TIMEOUT : CORE_RT_FAILED;
            s->rb_route_cause = rr->cause;
        }
    }
    s->rb_stop = CORE_SP_NOT_NEEDED;
    if (s->start_attempted) {
        if (sf->present) {
            s->rb_stop = sf->result == CORE_RES_OK ? CORE_SP_DONE
                         : sf->result == CORE_RES_TIMEOUT ? CORE_SP_TIMEOUT : CORE_SP_FAILED;
            if (sf->result != CORE_RES_OK)
                s->rb_stop_cause = sf->cause;
        } else if (sg->present)
            s->rb_stop = sg->result == CORE_RES_OK ? CORE_SP_GRACEFUL_DONE : CORE_SP_FORCED_PENDING;
        else
            s->rb_stop = CORE_SP_PENDING;
    }
    cx_trans(c, CORE_ROLLBACK);
    s->phase = CORE_PH_NONE;
    if (s->rb_contain == CORE_CT_PENDING)
        s->rb_contain_aid = cx_issue(c, CORE_K_CONTAIN, 0)->aid;
    if (s->rb_route == CORE_RT_PENDING)
        s->rb_route_aid = cx_issue(c, CORE_K_ROUTE_RESTORE, 0)->aid;
    if (s->rb_stop == CORE_SP_PENDING)
        s->rb_graceful_aid = cx_issue(c, CORE_K_STOP_GRACEFUL, 0)->aid;
    else if (s->rb_stop == CORE_SP_FORCED_PENDING)
        s->rb_forced_aid = cx_issue(c, CORE_K_STOP_FORCED, 0)->aid;
    c->ended = 1;
    cx_rb_terminal_check(c);
}

/* RV-8 */
static int recovery_valid(const core_state_t *st, const core_recovery_in_t *in, int64_t now_us)
{
    if (st->state != CORE_IDLE || st->step_count != 0u)
        return 0;
    if (in->has_tx > 1u || in->has_terminal > 1u || in->has_recovery > 1u || in->intent_mask >= 32u)
        return 0;
    if (in->last_rec > RV_ID_MAX || in->max_aid > RV_ID_MAX)
        return 0;
    if (!done_valid(&in->route_restore) || !done_valid(&in->stop_graceful) || !done_valid(&in->stop_forced))
        return 0;
    if (in->has_tx && (in->txid != st->txid || in->last_rec == 0u))
        return 0;
    return now_us >= 0 && now_us <= CORE_NOW_MAX_US && now_us >= st->last_now_us;
}

int core_recover(core_state_t *st, const core_recovery_in_t *in, int64_t now_us, core_output_t *out)
{
    core_state_t w;
    cx_t c;
    uint32_t i, n = 0, m;
    if (!st || !in || !out)
        return CORE_E_ARG; /* T-68 */
    if (!recovery_valid(st, in, now_us))
        return CORE_E_ARG; /* RV-8: nothing written */
    w = *st;
    {
        cx_t z = {0};
        c = z;
    }
    c.s = &w;
    c.now = now_us;
    w.step_count++;
    w.last_now_us = now_us;
    if (!cx_recovery_no_action(in)) {
        /* RV-3: counters and history flags from the journal prefix; nothing is assumed durable */
        m = in->intent_mask;
        w.next_rec = in->last_rec + 1u;
        w.next_aid = in->max_aid + 1u;
        w.durable_upto = 0;
        w.import_attempted = (m >> CORE_K_IMPORT) & 1u;
        w.stage_attempted = (m >> CORE_K_STAGE) & 1u;
        w.start_attempted = (m >> CORE_K_START) & 1u;
        w.route_switch_attempted = (m >> CORE_K_ROUTE_SWITCH) & 1u;
        w.containment_unavailable = 0;
        if (in->has_recovery) {
            rb_resume(&c, in); /* RV-10 */
        } else {
            /* RV-4: NOTE recovery, then the §8.1 entry (DECISION rollback, effects, terminal check) */
            cx_note(&c, CORE_N_RECOVERY, in->last_rec);
            cx_rb_enter(&c, CORE_R_RECOVERY, CORE_WHAT_NONE, 0, CORE_NONE, (int64_t)in->intent_mask,
                        (int64_t)in->max_aid, 0);
        }
    }
    /* emission as core_step (§7.3): J records, then effects (issued in kind order by §8.1), then reports; T-66 */
    if (c.overflow || c.nj + c.neff + c.nrep > w.cfg.act_cap) {
        out->n_trans = 0;
        out->n_act = 0;
        return CORE_E_CAPACITY;
    }
    for (i = 0; i < c.nj; i++)
        out->act[n++] = c.j[i];
    for (i = 0; i < c.neff; i++)
        out->act[n++] = c.eff[i];
    for (i = 0; i < c.nrep; i++)
        out->act[n++] = c.rep[i];
    out->n_act = n;
    out->n_trans = c.ntrans;
    for (i = 0; i < c.ntrans; i++)
        out->trans[i] = c.trans[i];
    *st = w;
    return CORE_OK;
}
