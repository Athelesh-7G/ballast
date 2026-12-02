#include "bv_gw.h"

#include <string.h>

const char *bv_state_name(int s) {
    return s == BV_ACTIVE ? "ACTIVE" : s == BV_DEGRADED ? "DEGRADED" : s == BV_UNAVAILABLE ? "UNAVAILABLE" : "?";
}

int bv_sm_transition(const bv_params *p, int state, int64_t late_degrade_win, int64_t late_unavail_win, int64_t late_recover_win,
                     int64_t late_unavail_recover_win, int64_t in_state_us) {
    switch (state) {
    case BV_ACTIVE:
        return late_degrade_win >= p->degrade_late ? BV_DEGRADED : BV_ACTIVE;
    case BV_DEGRADED:
        if (late_unavail_win >= p->unavail_late || in_state_us > p->degraded_max_us) return BV_UNAVAILABLE;
        if (late_recover_win == 0) return BV_ACTIVE;
        return BV_DEGRADED;
    case BV_UNAVAILABLE:
        return late_unavail_recover_win == 0 ? BV_ACTIVE : BV_UNAVAILABLE;
    default:
        return state;
    }
}

void bv_gw_init(bv_gw *g, const bv_params *p, int64_t t0_us, int64_t period_us) {
    memset(g, 0, sizeof *g);
    g->p = p;
    g->t0_us = t0_us;
    g->period_us = period_us;
    for (int i = 0; i < BV_PEND; i++) g->vcycle[i] = -1;
    g->state = BV_ACTIVE;
    g->ramp_steps = p->ramp_us / p->period_us;
}

int64_t bv_gw_deadline_of(const bv_gw *g, int64_t cycle) { return g->t0_us + cycle * g->period_us + g->p->deadline_us; }
int64_t bv_gw_next_deadline(const bv_gw *g) { return bv_gw_deadline_of(g, g->next_cycle); }

int64_t bv_gw_late_in_last(const bv_gw *g, int64_t n) {
    if (n > g->n_decided) n = g->n_decided;
    int64_t c = 0;
    for (int64_t i = 0; i < n; i++) c += g->hist[(g->n_decided - 1 - i) % BV_HIST_MAX];
    return c;
}

int bv_gw_ingest(bv_gw *g, const bv_cmd *c) {
    if (g->have_seq) {
        int32_t d = (int32_t)(c->cmd_seq - g->last_seq); /* serial-number arithmetic */
        if (d < 0) { g->dec_rejected++; return BV_IN_DEC; }
        if (d == 0) { g->dup_ignored++; return BV_IN_DUP; }
    }
    g->have_seq = 1;
    g->last_seq = c->cmd_seq;
    if (c->cycle < g->next_cycle) {
        g->discarded++;
        if (c->cycle >= 0) {
            int64_t k = c->cycle % BV_PEND;
            if (g->vcycle[k] == c->cycle && g->vlate[k] && c->visible_us <= bv_gw_deadline_of(g, c->cycle)) g->race_discarded++;
        }
        return BV_IN_DISCARDED;
    }
    if (c->cycle >= g->next_cycle + BV_PEND) { g->malformed++; return BV_IN_MALFORMED; }
    bv_pend_slot *s = &g->pend[c->cycle % BV_PEND];
    if (s->valid && s->cycle == c->cycle) { g->dup_ignored++; return BV_IN_DUP; }
    s->valid = 1;
    s->cycle = c->cycle;
    s->cmd = *c;
    return BV_IN_ATTACHED;
}

static void apply(bv_gw *g, int fresh, double cmd, int entered_unavail, int left_unavail) {
    if (entered_unavail) { g->ramp_kind = 1; g->ramp_k = 0; g->ramp_from = g->applied; }
    if (left_unavail) { g->ramp_kind = 2; g->ramp_k = 0; }
    if (g->state == BV_UNAVAILABLE) {
        if (g->ramp_k < g->ramp_steps) g->ramp_k++;
        g->applied = g->ramp_from * (1.0 - (double)g->ramp_k / (double)g->ramp_steps);
        if (g->ramp_k >= g->ramp_steps) g->applied = 0.0;
        return;
    }
    if (g->ramp_kind == 2) {
        g->ramp_k++;
        if (fresh) g->applied = cmd * ((double)g->ramp_k / (double)g->ramp_steps);
        if (g->ramp_k >= g->ramp_steps) g->ramp_kind = 0;
        return;
    }
    g->ramp_kind = 0;
    if (fresh) g->applied = cmd;
}

int bv_gw_decide(bv_gw *g, int64_t now_us, bv_verdict *out, int max_out) {
    const bv_params *p = g->p;
    int n = 0;
    while (n < max_out) {
        int64_t c = g->next_cycle;
        int64_t rel = g->t0_us + c * g->period_us, D = rel + p->deadline_us;
        bv_pend_slot *s = &g->pend[c % BV_PEND];
        int has = s->valid && s->cycle == c;
        int fresh;
        if (has && s->cmd.visible_us <= D) fresh = 1;
        else if (now_us >= D) fresh = 0;
        else break;
        bv_verdict *v = &out[n++];
        memset(v, 0, sizeof *v);
        v->cycle = c;
        v->fresh = fresh;
        v->late = !fresh;
        v->release_us = rel;
        v->deadline_us = D;
        v->handled_us = now_us;
        v->cmd_seq = has ? s->cmd.cmd_seq : 0;
        v->visible_us = has ? s->cmd.visible_us : -1;
        v->e2e_us = has ? s->cmd.visible_us - rel : -1;
        v->rx_delay_us = has ? now_us - s->cmd.visible_us : -1;
        v->warn = fresh && v->e2e_us > p->warn_us;
        v->gw_late_handling = fresh && now_us > D;
        double cmd = has ? s->cmd.delta_lka : 0.0;
        if (has && !fresh) g->discarded++; /* arrived after its deadline: never applied */
        s->valid = 0;
        g->vcycle[c % BV_PEND] = c;
        g->vlate[c % BV_PEND] = (uint8_t)!fresh;
        if (fresh) g->fresh_total++;
        else g->late_total++;
        /* verdict into the window, then ONE state evaluation for this cycle */
        g->hist[g->n_decided % BV_HIST_MAX] = (uint8_t)!fresh;
        g->n_decided++;
        int64_t in_state_us = (c - g->state_enter_cycle) * g->period_us;
        int ns = bv_sm_transition(p, g->state, bv_gw_late_in_last(g, p->degrade_window), bv_gw_late_in_last(g, p->unavail_window),
                                  bv_gw_late_in_last(g, p->recover_window), bv_gw_late_in_last(g, p->unavail_recover_window), in_state_us);
        int entered_unavail = ns == BV_UNAVAILABLE && g->state != BV_UNAVAILABLE;
        int left_unavail = g->state == BV_UNAVAILABLE && ns != BV_UNAVAILABLE;
        if (ns != g->state) { g->state = ns; g->state_enter_cycle = c; }
        apply(g, fresh, cmd, entered_unavail, left_unavail);
        v->state = g->state;
        v->applied_delta = g->applied;
        g->next_cycle = c + 1;
    }
    return n;
}
