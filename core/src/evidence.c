/* core/src/evidence.c: signal status, freshness, sample and mode processing, aggregation (SPEC §9, §10). */
#include "core_int.h"

int64_t cx_ms(uint32_t ms) { return (int64_t)ms * 1000; }
int64_t cx_s(uint32_t s) { return (int64_t)s * 1000000; }

const core_sig_t *cx_sig_c(const core_state_t *s, uint32_t sig, uint32_t fn)
{
    if (sig < CORE_NSIG_CAND)
        return &s->sig[sig];
    if (sig == CORE_SIG_FN && fn < s->nfn && fn < CORE_FN_MAX)
        return &s->fn[fn];
    return NULL;
}

core_sig_t *cx_sig(core_state_t *s, uint32_t sig, uint32_t fn)
{
    if (sig < CORE_NSIG_CAND)
        return &s->sig[sig];
    if (sig == CORE_SIG_FN && fn < s->nfn && fn < CORE_FN_MAX)
        return &s->fn[fn];
    return NULL;
}

/* §9.1: functions max_age_ms; candidate_ready cfg.ready_max_age_ms; the others OTHER_MAX_AGE_MS */
int64_t cx_max_age_us(const core_state_t *s, uint32_t sig, uint32_t fn)
{
    if (sig == CORE_SIG_FN && fn < CORE_FN_MAX)
        return cx_ms(s->prof[fn].max_age_ms);
    if (sig == CORE_SIG_READY)
        return cx_ms(s->cfg.ready_max_age_ms);
    return cx_ms(CORE_OTHER_MAX_AGE_MS);
}

/* §9.2: t_sub := now, all flags cleared */
void cx_subscribe(core_state_t *s, uint32_t sig, int64_t now)
{
    core_sig_t *g = &s->sig[sig];
    g->subscribed = 1;
    g->t_sub_us = now;
    g->has_fresh = g->value = g->unk_obs = g->unk_reason = g->stale_seen = 0;
    g->last_fresh_us = 0;
    g->m1 = g->m2 = g->m3 = 0;
}

int cx_colocated(const core_state_t *s, uint32_t fn) { return s->prof[fn].cpu == s->man.cpu_affinity; }

/* §9.3 route_confirmed: PREV before the switch effect, CAND after the switch completion was processed,
 * in transition while the switch effect is outstanding */
uint32_t cx_route_expected(const core_state_t *s)
{
    if (s->switch_done)
        return CORE_BACKEND_CAND;
    if (s->state == CORE_PROMOTE && s->phase == CORE_PH_EFFECT_WAIT)
        return CX_IN_TRANSITION;
    return CORE_BACKEND_PREV;
}

uint32_t core_signal_status(const core_state_t *st, uint32_t sig, uint32_t fn, int64_t now_us, uint32_t *reason)
{
    uint32_t v = CORE_UNKNOWN, r = CORE_R_NEVER_PUBLISHED;
    const core_sig_t *g = st ? cx_sig_c(st, sig, fn) : NULL;
    if (g && g->subscribed) {
        int64_t ma = cx_max_age_us(st, sig, fn);
        if (g->unk_obs) {
            r = g->unk_reason;
        } else if (g->has_fresh && now_us - g->last_fresh_us < ma) {
            v = g->value;
            r = CORE_R_NONE;
        } else if (g->has_fresh) {
            r = g->stale_seen ? CORE_R_STALE_SAMPLE : CORE_R_MISSING_HEARTBEAT;
        } else if (now_us - g->t_sub_us < ma) {
            r = CORE_R_AWAITING_FIRST_SAMPLE;
        } else {
            r = g->stale_seen ? CORE_R_STALE_SAMPLE : CORE_R_NEVER_PUBLISHED;
        }
    }
    if (reason)
        *reason = r;
    return v;
}

int64_t core_signal_elapsed(const core_state_t *st, uint32_t sig, uint32_t fn, int64_t now_us)
{
    const core_sig_t *g = st ? cx_sig_c(st, sig, fn) : NULL;
    if (!g)
        return 0;
    return now_us - (g->has_fresh ? g->last_fresh_us : g->t_sub_us);
}

/* §10: any FAIL => FAIL; else any UNKNOWN => UNKNOWN; else PASS. P = 4 candidate signals + every function;
 * C = 4 candidate signals + the co-located functions. */
uint32_t core_set_status(const core_state_t *st, uint32_t set, int64_t now_us)
{
    uint32_t i, any_fail = 0, any_unk = 0;
    if (!st)
        return CORE_UNKNOWN;
    for (i = 0; i < CORE_NSIG_CAND + st->nfn && i < CORE_NSIG_CAND + CORE_FN_MAX; i++) {
        uint32_t sig = i < CORE_NSIG_CAND ? i : CORE_SIG_FN, fn = i < CORE_NSIG_CAND ? 0u : i - CORE_NSIG_CAND;
        uint32_t v;
        if (sig == CORE_SIG_FN && set == CORE_SET_C && !cx_colocated(st, fn))
            continue;
        if (!cx_consulted(st, sig)) /* D9: P_R / C_R */
            continue;
        v = core_signal_status(st, sig, fn, now_us, NULL);
        if (v == CORE_FAIL)
            any_fail = 1;
        else if (v != CORE_PASS)
            any_unk = 1;
    }
    if (cx_mode_member_unknown(st, now_us)) /* D8: the vehicle_mode member of a restricted manifest */
        any_unk = 1;
    return any_fail ? CORE_FAIL : any_unk ? CORE_UNKNOWN : CORE_PASS;
}

/* §9.3 malformed sample (Q-6) */
static int sample_valid(const core_state_t *s, const core_event_t *e)
{
    switch (e->sig) {
    case CORE_SIG_READY:
    case CORE_SIG_ALIVE:
        return e->a >= 1u && e->a <= 3u;
    case CORE_SIG_PRIORITY:
    case CORE_SIG_ROUTE:
        return e->a == CORE_OBSERVED || e->a == 3u;
    case CORE_SIG_FN:
        return e->fn < s->nfn && e->a <= s->prof[e->fn].budget_samples && e->b <= e->a && e->c <= e->a;
    default:
        return 0;
    }
}

void cx_on_sample(cx_t *c, const core_event_t *e)
{
    core_state_t *s = c->s;
    uint32_t ref = e->sig == CORE_SIG_FN ? 4u + e->fn : e->sig;
    uint32_t v = CORE_UNKNOWN, r = CORE_R_NONE;
    int64_t m1 = 0, m2 = 0, m3 = 0;
    core_sig_t *g;
    if (s->state == CORE_ROLLBACK || cx_terminal(s->state)) {
        cx_ignore_silent(c);
        return;
    }
    if (e->ts_us > c->now) {
        cx_ignore(c, CORE_N_FUTURE_TIMESTAMP, ref);
        return;
    }
    if (!sample_valid(s, e)) {
        cx_ignore(c, CORE_N_INVALID_SAMPLE, ref);
        return;
    }
    g = cx_sig(s, e->sig, e->fn);
    if (!g || !g->subscribed) {
        cx_ignore(c, CORE_N_NOT_SUBSCRIBED, ref);
        return;
    }
    if ((g->has_fresh && e->ts_us <= g->last_fresh_us) || (!g->has_fresh && e->ts_us < g->t_sub_us)) {
        g->stale_seen = 1;
        cx_ignore(c, CORE_N_STALE_SAMPLE, ref);
        return;
    }
    switch (e->sig) {
    case CORE_SIG_READY:
        if (e->a == CORE_READY)
            v = CORE_PASS;
        else
            r = e->a == CORE_NOT_READY ? CORE_R_NOT_READY : CORE_R_PROBE_TIMEOUT;
        m1 = e->a;
        break;
    case CORE_SIG_ALIVE:
        if (e->a == CORE_RUNNING)
            v = CORE_PASS;
        else if (e->a == CORE_NOT_RUNNING)
            v = CORE_FAIL;
        else
            r = CORE_R_UNAVAILABLE;
        m1 = e->a;
        break;
    case CORE_SIG_PRIORITY:
        if (e->a == CORE_OBSERVED) {
            v = e->b > s->man.priority_cap ? CORE_FAIL : CORE_PASS;
            m1 = e->b;
            m2 = s->man.priority_cap;
        } else {
            r = CORE_R_UNAVAILABLE;
        }
        break;
    case CORE_SIG_ROUTE: {
        uint32_t exp = cx_route_expected(s);
        if (e->a != CORE_OBSERVED) {
            r = CORE_R_UNAVAILABLE;
        } else if (exp == CX_IN_TRANSITION) {
            r = CORE_R_ROUTE_IN_TRANSITION;
        } else {
            v = e->b == exp ? CORE_PASS : CORE_FAIL;
            m1 = e->b;
            m2 = exp;
        }
        break;
    }
    default: { /* function window (§9.3, Q-5) */
        const core_profile_t *p = &s->prof[e->fn];
        if (e->b > p->max_misses || (p->has_warn_budget && e->c > p->max_warnings))
            v = CORE_FAIL;
        else if (e->a < p->budget_samples)
            r = CORE_R_INCOMPLETE;
        else
            v = CORE_PASS;
        m1 = e->b;
        m2 = e->c;
        m3 = e->a;
        break;
    }
    }
    if (v != CORE_UNKNOWN) {
        if (c->now - e->ts_us >= cx_max_age_us(s, e->sig, e->fn)) {
            g->stale_seen = 1;
            cx_ignore(c, CORE_N_STALE_SAMPLE, ref);
            return;
        }
        g->has_fresh = 1;
        g->last_fresh_us = e->ts_us;
        g->value = v;
        g->m1 = m1;
        g->m2 = m2;
        g->m3 = m3;
        g->unk_obs = 0;
        g->unk_reason = CORE_R_NONE;
        g->stale_seen = 0;
    } else {
        g->unk_obs = 1;
        g->unk_reason = r;
    }
}

/* §9.3 mode samples: CX_NO_NOTE if the sample is applied, else the ignored class */
uint32_t cx_mode_class(const core_state_t *s, uint32_t mode, uint32_t seq, int64_t ts, int64_t now)
{
    if (ts > now)
        return CORE_N_FUTURE_TIMESTAMP;
    if (mode != CORE_MODE_PARKED && mode != CORE_MODE_DRIVE)
        return CORE_N_INVALID_SAMPLE;
    if (s->mode_known && seq <= s->mode_seq)
        return CORE_N_MODE_STALE;
    return CX_NO_NOTE;
}

void cx_mode_set(core_state_t *s, uint32_t mode, uint32_t seq, int64_t ts)
{
    s->mode_known = 1;
    s->mode = mode;
    s->mode_seq = seq;
    s->mode_ts_us = ts;
}

int cx_mode_value_allowed(const core_state_t *s, uint32_t mode)
{
    return (mode == CORE_MODE_PARKED || mode == CORE_MODE_DRIVE) && ((s->man.allowed_modes >> mode) & 1u) != 0u;
}

int cx_mode_allowed(const core_state_t *s) { return s->mode_known && cx_mode_value_allowed(s, s->mode); }

/* D8 (§3.6): restricted manifest, stale mode, U(now), the HOLD reason */
int cx_restricted(const core_state_t *s) { return s->man.allowed_modes != 6u; }

int cx_mode_stale(const core_state_t *s, int64_t now)
{
    return cx_restricted(s) && s->mode_known && now - s->mode_ts_us >= cx_ms(s->cfg.mode_max_age_ms);
}

int cx_mode_usable(const core_state_t *s, int64_t now) { return cx_mode_allowed(s) && !cx_mode_stale(s, now); }

/* §10: the vehicle_mode member of P and C is PASS iff the mode is known and not stale (its value is judged elsewhere) */
int cx_mode_member_unknown(const core_state_t *s, int64_t now)
{
    return cx_restricted(s) && (!s->mode_known || cx_mode_stale(s, now));
}

uint32_t cx_mode_hold_reason(const core_state_t *s)
{
    return cx_mode_allowed(s) ? CORE_R_MODE_UNAVAILABLE : CORE_R_MODE_NOT_ALLOWED;
}

/* D9 (§10): readiness_only consults neither candidate_priority nor the protected functions */
int cx_consulted(const core_state_t *s, uint32_t sig)
{
    return s->cfg.policy_mode != CORE_POLICY_READINESS_ONLY || (sig != CORE_SIG_PRIORITY && sig != CORE_SIG_FN);
}
