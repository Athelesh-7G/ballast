/* core/src/profile.c: validation of the configuration, the function profiles and the manifest
 * (SPEC §2, §3.2, §3.3, §3.4). */
#include "core_int.h"

static int in_range(uint32_t v, uint32_t lo, uint32_t hi) { return v >= lo && v <= hi; }

int core_config_valid(const core_config_t *c)
{
    const uint32_t d[] = {c ? c->journal_timeout_ms : 0u,     c ? c->check_timeout_ms : 0u,
                          c ? c->import_timeout_ms : 0u,      c ? c->stage_timeout_ms : 0u,
                          c ? c->start_timeout_ms : 0u,       c ? c->route_switch_timeout_ms : 0u,
                          c ? c->remove_timeout_ms : 0u,      c ? c->contain_timeout_ms : 0u,
                          c ? c->route_restore_timeout_ms : 0u, c ? c->stop_grace_ms : 0u,
                          c ? c->stop_forced_timeout_ms : 0u, c ? c->ready_max_age_ms : 0u};
    size_t i;
    if (!c)
        return 0;
    for (i = 0; i < sizeof d / sizeof d[0]; i++)
        if (!in_range(d[i], 1u, CORE_MS_MAX))
            return 0;
    return in_range(c->ignored_note_cap, 1u, CORE_NOTE_CAP_MAX) && in_range(c->act_cap, 1u, CORE_ACT_CAP_MAX) &&
           in_range(c->mode_max_age_ms, 1u, CORE_MS_MAX) && c->policy_mode <= CORE_POLICY_READINESS_ONLY; /* T-75 */
}

int core_profiles_valid(uint32_t nfn, const core_profile_t *prof)
{
    uint32_t i;
    if (!prof || nfn < 1u || nfn > CORE_FN_MAX)
        return 0;
    for (i = 0; i < nfn; i++) {
        const core_profile_t *p = &prof[i];
        if (!in_range(p->period_us, 1u, CORE_MS_MAX) || !in_range(p->deadline_us, 1u, CORE_MS_MAX) ||
            !in_range(p->warn_us, 1u, CORE_MS_MAX) || !in_range(p->window_ms, 1u, CORE_MS_MAX) ||
            !in_range(p->max_age_ms, 1u, CORE_MS_MAX) || !in_range(p->unknown_reaction_ms, 1u, CORE_MS_MAX))
            return 0;
        if (p->safety_relevant > 1u || p->has_warn_budget > 1u)
            return 0;
        if (p->max_age_ms >= p->unknown_reaction_ms) /* plan §4A.8 constraint */
            return 0;
        if ((uint64_t)p->window_ms * 1000u != (uint64_t)p->budget_samples * p->period_us)
            return 0;
    }
    return 1;
}

int core_manifest_valid(const core_state_t *st, const core_manifest_t *m)
{
    uint32_t i;
    if (!st || !m)
        return 0;
    if (!in_range(m->precondition_timeout_s, 1u, CORE_S_MAX) || !in_range(m->evidence_timeout_s, 1u, CORE_S_MAX) ||
        !in_range(m->watch_evidence_timeout_s, 1u, CORE_S_MAX) || !in_range(m->readiness_timeout_s, 1u, CORE_S_MAX) ||
        m->hold_down_s > CORE_S_MAX || m->rollback_window_s > CORE_S_MAX)
        return 0;
    if (!in_range(m->probe_timeout_ms, 1u, CORE_MS_MAX) || !in_range(m->window_ms, 1u, CORE_MS_MAX))
        return 0;
    if (m->allowed_modes == 0u || (m->allowed_modes & ~6u) != 0u)
        return 0;
    if ((m->recheck & ~3u) != 0u || !in_range(m->priority_cap, 1u, 255u) || m->cpu_affinity >= 32u)
        return 0;
    for (i = 0; i < st->nfn && i < CORE_FN_MAX; i++) {
        const core_profile_t *p = &st->prof[i];
        if (((p->allowed_cpu_mask >> m->cpu_affinity) & 1u) == 0u)
            return 0;
        if (m->window_ms != p->window_ms)
            return 0;
        if (cx_ms(p->max_age_ms) >= cx_s(m->evidence_timeout_s))
            return 0;
    }
    if (cx_ms(CORE_OTHER_MAX_AGE_MS) >= cx_s(m->watch_evidence_timeout_s) ||
        cx_ms(CORE_OTHER_MAX_AGE_MS) >= cx_s(m->evidence_timeout_s))
        return 0;
    if (m->allowed_modes != 6u && (cx_ms(st->cfg.mode_max_age_ms) >= cx_s(m->evidence_timeout_s) ||
                                   cx_ms(st->cfg.mode_max_age_ms) >= cx_s(m->watch_evidence_timeout_s)))
        return 0; /* T-76: a restricted manifest's stale mode reaches its timer (D8) */
    return cx_ms(st->cfg.ready_max_age_ms) < cx_s(m->readiness_timeout_s);
}
