/* core/src/actions.c: output assembly helpers and the outstanding-action table (SPEC §5, §7.3, §12.1, §12.4, §12.7). */
#include "core_int.h"

int cx_terminal(uint32_t state)
{
    return state == CORE_COMMITTED || state == CORE_REJECTED || state == CORE_ROLLED_BACK || state == CORE_ATTENTION;
}

int cx_forward(uint32_t state)
{
    return state == CORE_IMPORT || state == CORE_STAGE || state == CORE_START || state == CORE_PROMOTE;
}

static core_action_t *slot(cx_t *c, core_action_t *arr, uint32_t *n)
{
    core_action_t *a;
    if (*n >= CORE_ACT_CAP_MAX) {
        c->overflow = 1;
        a = &c->scratch;
    } else {
        a = &arr[(*n)++];
    }
    {
        core_action_t z = {0};
        *a = z;
    }
    return a;
}

/* a journal record: rec from next_rec in production order (J records lead the output, §7.3) */
core_jrec_t *cx_j(cx_t *c, uint32_t type, uint32_t name)
{
    core_action_t *a = slot(c, c->j, &c->nj);
    a->cls = CORE_ACT_J;
    a->j.rec = c->s->next_rec++;
    a->j.txid = c->s->txid;
    a->j.type = type;
    a->j.name = name;
    a->j.fn = CORE_NONE;
    return &a->j;
}

void cx_note(cx_t *c, uint32_t name, uint32_t ref) { cx_j(c, CORE_J_NOTE, name)->ref = ref; }

/* §12.4: one ignored event per step; the first ignored_note_cap give a NOTE, the rest are suppressed */
void cx_ignore(cx_t *c, uint32_t name, uint32_t ref)
{
    core_state_t *s = c->s;
    s->ignored_events++;
    if (s->ignored_notes < s->cfg.ignored_note_cap) {
        s->ignored_notes++;
        c->ign = 1;
        c->ign_name = name;
        c->ign_ref = ref;
    } else {
        s->ignored_suppressed++;
    }
}

void cx_ignore_silent(cx_t *c) { c->s->ignored_events++; }

void cx_eff(cx_t *c, uint32_t kind, uint32_t aid, int64_t deadline_us, uint32_t arg)
{
    core_action_t *a = slot(c, c->eff, &c->neff);
    a->cls = CORE_ACT_EFF;
    a->eff.kind = kind;
    a->eff.txid = c->s->txid;
    a->eff.aid = aid;
    a->eff.deadline_us = deadline_us;
    a->eff.arg = arg;
}

void cx_report(cx_t *c, uint32_t what, uint32_t rec)
{
    core_action_t *a = slot(c, c->rep, &c->nrep);
    a->cls = CORE_ACT_REPORT;
    a->rep.txid = c->s->txid;
    a->rep.what = what;
    a->rep.rec = rec;
}

void cx_trans(cx_t *c, uint32_t to)
{
    if (c->ntrans >= CORE_TRANS_MAX) {
        c->overflow = 1;
    } else {
        c->trans[c->ntrans].from = c->s->state;
        c->trans[c->ntrans].to = to;
        c->ntrans++;
    }
    c->s->state = to;
}

/* a new outstanding action with the next aid (§12.1); EFFECT not yet emitted */
core_act_entry_t *cx_act_new(cx_t *c, uint32_t kind)
{
    core_state_t *s = c->s;
    core_act_entry_t *a;
    if (s->n_actions >= CORE_ACTION_MAX) {
        c->overflow = 1;
        a = &s->actions[CORE_ACTION_MAX - 1]; /* never committed: the step fails with E_CAPACITY */
    } else {
        a = &s->actions[s->n_actions++];
    }
    {
        core_act_entry_t z = {0};
        *a = z;
    }
    a->aid = s->next_aid++;
    a->kind = kind;
    a->status = CORE_AS_OUTSTANDING;
    return a;
}

core_act_entry_t *cx_act_find(core_state_t *s, uint32_t aid)
{
    uint32_t i;
    for (i = 0; i < s->n_actions && i < CORE_ACTION_MAX; i++)
        if (s->actions[i].aid == aid)
            return &s->actions[i];
    return NULL;
}

const core_act_entry_t *cx_act_find_c(const core_state_t *s, uint32_t aid)
{
    uint32_t i;
    for (i = 0; i < s->n_actions && i < CORE_ACTION_MAX; i++)
        if (s->actions[i].aid == aid)
            return &s->actions[i];
    return NULL;
}

/* §5.3 deadlines */
int64_t cx_timeout_us(const core_state_t *s, uint32_t kind)
{
    const core_config_t *f = &s->cfg;
    switch (kind) {
    case CORE_K_IMPORT: return cx_ms(f->import_timeout_ms);
    case CORE_K_STAGE: return cx_ms(f->stage_timeout_ms);
    case CORE_K_START: return cx_ms(f->start_timeout_ms);
    case CORE_K_ROUTE_SWITCH: return cx_ms(f->route_switch_timeout_ms);
    case CORE_K_REMOVE_PREVIOUS: return cx_ms(f->remove_timeout_ms);
    case CORE_K_CONTAIN: return cx_ms(f->contain_timeout_ms);
    case CORE_K_ROUTE_RESTORE: return cx_ms(f->route_restore_timeout_ms);
    case CORE_K_STOP_GRACEFUL: return cx_ms(f->stop_grace_ms);
    default: return cx_ms(f->stop_forced_timeout_ms);
    }
}

/* a rollback action: new aid at emission, EFFECT emitted at once (§12.1) */
core_act_entry_t *cx_issue(cx_t *c, uint32_t kind, uint32_t arg)
{
    core_act_entry_t *a = cx_act_new(c, kind);
    a->issued = 1;
    a->deadline_us = c->now + cx_timeout_us(c->s, kind);
    cx_eff(c, kind, a->aid, a->deadline_us, arg);
    return a;
}
