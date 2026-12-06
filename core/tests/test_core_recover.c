/* core/tests/test_core_recover.c: the recovery entry core_recover (docs/SPEC.md §12.8 RV-1 … RV-9, §13 BI-7;
 * Q-39 / DR-C1 option (a), decided 2026-12-06). Written from the SPEC text before the implementation (PROMPT 25 R2).
 * A table of journal-prefix classes -> the expected record sequence; configuration SPEC §14.2 (contain 50 ms,
 * route restore 100 ms, graceful stop 200 ms); every recovery runs on a fresh core_init state (txid 7, now 0). */
#include "th.h"

#define K(k) (1u << (k))
#define M_IMPORT K(CORE_K_IMPORT)
#define M_STAGE K(CORE_K_STAGE)
#define M_START K(CORE_K_START)
#define M_SWITCH K(CORE_K_ROUTE_SWITCH)
#define M_REMOVE K(CORE_K_REMOVE_PREVIOUS)

static char RT[16384]; /* trace of the last recovery step */

static core_recovery_in_t rin(uint32_t has_tx, uint32_t last_rec, uint32_t max_aid, uint32_t mask, uint32_t term,
                              uint32_t recov)
{
    core_recovery_in_t in;
    memset(&in, 0, sizeof in);
    in.has_tx = has_tx;
    in.txid = 7;
    in.last_rec = last_rec;
    in.max_aid = max_aid;
    in.intent_mask = mask;
    in.has_terminal = term;
    in.has_recovery = recov;
    return in;
}

/* one recovery step on T; the trace (RECOVER line, ST, AC) goes to RT */
static int R(int64_t now, const core_recovery_in_t *in)
{
    core_trace_t t;
    memset(&T->out, 0, sizeof T->out);
    T->rc = core_recover(&T->st, in, now, &T->out);
    T->now = now;
    RT[0] = '\0';
    if (T->rc == CORE_OK) {
        core_trace_begin(&t, RT, sizeof RT);
        core_trace_recover(&t, T->st.step_count, now, in, &T->out);
    }
    return T->rc;
}
#define CK_RT(want) th_ck_str(RT, (want), __FILE__, __LINE__)

/* fresh state, then recover at now */
static int fresh_R(int64_t now, const core_recovery_in_t *in)
{
    th_init_mirror();
    return R(now, in);
}

static int n_j(const core_output_t *o)
{
    uint32_t i;
    int n = 0;
    for (i = 0; i < o->n_act && i < CORE_ACT_CAP_MAX; i++)
        if (o->act[i].cls == CORE_ACT_J)
            n++;
    return n;
}
static int has_j(const core_output_t *o, uint32_t type, uint32_t name, uint32_t reason)
{
    uint32_t i;
    for (i = 0; i < o->n_act && i < CORE_ACT_CAP_MAX; i++)
        if (o->act[i].cls == CORE_ACT_J && o->act[i].j.type == type && o->act[i].j.name == name &&
            (reason == CORE_NONE || o->act[i].j.reason == reason))
            return 1;
    return 0;
}
static core_rb_done_t dn(uint32_t result, uint32_t cause)
{
    core_rb_done_t d;
    d.present = 1;
    d.result = result;
    d.cause = cause;
    return d;
}
/* RV-7: the input extended by the step's own journal records */
static core_recovery_in_t extend(const core_recovery_in_t *in, const core_output_t *o)
{
    core_recovery_in_t x = *in;
    x.last_rec = in->last_rec + (uint32_t)n_j(o);
    if (has_j(o, CORE_J_DECISION, CORE_D_ROLLBACK, CORE_R_RECOVERY)) {
        x.has_recovery = 1; /* J-28: the new DECISION rollback ends the earlier rollback's DONEs */
        memset(&x.route_restore, 0, sizeof x.route_restore);
        memset(&x.stop_graceful, 0, sizeof x.stop_graceful);
        memset(&x.stop_forced, 0, sizeof x.stop_forced);
    }
    if (has_j(o, CORE_J_DECISION, CORE_D_TERMINAL, CORE_NONE))
        x.has_terminal = 1;
    return x;
}
/* the input a real core would leave: its history flags, record and action counters */
static core_recovery_in_t in_of(const core_state_t *s, uint32_t last_rec)
{
    return rin(1, last_rec, s->next_aid - 1u, (s->import_attempted ? M_IMPORT : 0u) | (s->stage_attempted ? M_STAGE : 0u) |
                   (s->start_attempted ? M_START : 0u) | (s->route_switch_attempted ? M_SWITCH : 0u),
               0, 0);
}
static int no_action(void)
{
    return T->rc == CORE_OK && T->out.n_act == 0 && T->out.n_trans == 0 && T->st.state == CORE_IDLE;
}

/* ---------------------------------------------------------------- RV-2: no action */
static void RV2_pos_empty_journal_no_action(void)
{
    core_recovery_in_t in = rin(0, 0, 0, 0, 0, 0);
    CK(fresh_R(10000, &in) == CORE_OK);
    CK(no_action());
    CK(T->st.step_count == 1 && T->st.last_now_us == 10000);
    CK_RT("EV 1 10000 RECOVER tx=- last=0 aid=0 intents=- terminal=0 recovery=0 route_restore=- stop_graceful=- stop_forced=-\n");
}
static void RV2_pos_terminal_record_no_action(void)
{
    uint32_t m;
    for (m = 0; m < 32u; m++) { /* whatever the INTENTs: a terminal record means no action */
        core_recovery_in_t in = rin(1, 14, 5, m, 1, 0);
        CK(fresh_R(10000, &in) == CORE_OK);
        CK(no_action());
    }
    {
        core_recovery_in_t in = rin(1, 14, 5, M_IMPORT | M_STAGE | M_START | M_SWITCH | M_REMOVE, 1, 0);
        fresh_R(10000, &in);
        CK_RT("EV 1 10000 RECOVER tx=7 last=14 aid=5 intents=import,stage,start,route_switch,remove_previous "
              "terminal=1 recovery=0 route_restore=- stop_graceful=- stop_forced=-\n");
    }
}
static void RV2_pos_completed_recovery_no_action(void)
{
    /* C-16 (Q-57 (b)): an earlier recovery WITH its terminal record yields nothing (was: any earlier recovery) */
    core_recovery_in_t in = rin(1, 13, 4, M_IMPORT | M_STAGE | M_START | M_SWITCH, 1, 1);
    in.route_restore = dn(CORE_RES_OK, CORE_CAUSE_NONE);
    CK(fresh_R(10000, &in) == CORE_OK);
    CK(no_action());
    CK_RT("EV 1 10000 RECOVER tx=7 last=13 aid=4 intents=import,stage,start,route_switch terminal=1 recovery=1 "
          "route_restore=ok:- stop_graceful=- stop_forced=-\n");
}
static void RV2_neg_non_terminal_transaction_acts(void)
{
    core_recovery_in_t in = rin(1, 2, 0, 0, 0, 0); /* update_request and check_passed only */
    CK(fresh_R(10000, &in) == CORE_OK);
    CK(T->out.n_act > 0 && T->st.state != CORE_IDLE);
}

/* ---------------------------------------------------------------- RV-3, RV-4: the fixed record sequence */
static void RV4_pos_start_intent_only_note_decision_contain_stop(void)
{
    core_recovery_in_t in = rin(1, 8, 3, M_IMPORT | M_STAGE | M_START, 0, 0);
    CK(fresh_R(10000, &in) == CORE_OK);
    CK_RT("EV 1 10000 RECOVER tx=7 last=8 aid=3 intents=import,stage,start terminal=0 recovery=0 route_restore=- stop_graceful=- stop_forced=-\n"
          "ST 1 IDLE ROLLBACK\n"
          "AC 1 0 J rec=9 tx=7 type=NOTE name=recovery ref=8\n"
          "AC 1 1 J rec=10 tx=7 type=DECISION name=rollback reason=recovery what=- fn=- m1=7 m2=3 m3=0 "
          "contain=pending route=not_needed stop=pending\n"
          "AC 1 2 EFF kind=contain tx=7 aid=4 deadline=60000 arg=0\n"
          "AC 1 3 EFF kind=stop_graceful tx=7 aid=5 deadline=210000 arg=0\n");
    CK(T->st.state == CORE_ROLLBACK && T->st.next_rec == 11 && T->st.next_aid == 6 && T->st.durable_upto == 0);
    CK(T->st.start_attempted == 1 && T->st.route_switch_attempted == 0 && T->st.containment_unavailable == 0);
}
static void RV4_neg_start_only_no_route_restore(void)
{
    core_recovery_in_t in = rin(1, 8, 3, M_IMPORT | M_STAGE | M_START, 0, 0);
    fresh_R(10000, &in);
    CK(th_eff(CORE_K_ROUTE_RESTORE) == NULL && T->st.rb_route == CORE_RT_NOT_NEEDED);
}
static void RV4_pos_route_switch_and_start_restore_and_stop(void)
{
    core_recovery_in_t in = rin(1, 11, 4, M_IMPORT | M_STAGE | M_START | M_SWITCH, 0, 0);
    CK(fresh_R(10000, &in) == CORE_OK);
    CK_RT("EV 1 10000 RECOVER tx=7 last=11 aid=4 intents=import,stage,start,route_switch terminal=0 recovery=0 route_restore=- stop_graceful=- stop_forced=-\n"
          "ST 1 IDLE ROLLBACK\n"
          "AC 1 0 J rec=12 tx=7 type=NOTE name=recovery ref=11\n"
          "AC 1 1 J rec=13 tx=7 type=DECISION name=rollback reason=recovery what=- fn=- m1=15 m2=4 m3=0 "
          "contain=pending route=pending stop=pending\n"
          "AC 1 2 EFF kind=contain tx=7 aid=5 deadline=60000 arg=0\n"
          "AC 1 3 EFF kind=route_restore tx=7 aid=6 deadline=110000 arg=0\n"
          "AC 1 4 EFF kind=stop_graceful tx=7 aid=7 deadline=210000 arg=0\n");
}
static void RV4_neg_no_start_no_contain_no_stop(void)
{
    core_recovery_in_t in = rin(1, 4, 1, M_IMPORT, 0, 0);
    fresh_R(10000, &in);
    CK(th_eff(CORE_K_CONTAIN) == NULL && th_eff(CORE_K_STOP_GRACEFUL) == NULL && th_eff(CORE_K_ROUTE_RESTORE) == NULL);
    CK(T->st.state == CORE_ROLLED_BACK);
}
static void RV4_pos_no_intent_rolled_back_at_once(void)
{
    core_recovery_in_t in = rin(1, 2, 0, 0, 0, 0);
    CK(fresh_R(10000, &in) == CORE_OK);
    CK_RT("EV 1 10000 RECOVER tx=7 last=2 aid=0 intents=- terminal=0 recovery=0 route_restore=- stop_graceful=- stop_forced=-\n"
          "ST 1 IDLE ROLLBACK\n"
          "ST 1 ROLLBACK ROLLED_BACK\n"
          "AC 1 0 J rec=3 tx=7 type=NOTE name=recovery ref=2\n"
          "AC 1 1 J rec=4 tx=7 type=DECISION name=rollback reason=recovery what=- fn=- m1=0 m2=0 m3=0 "
          "contain=not_needed route=not_needed stop=not_needed\n"
          "AC 1 2 J rec=5 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=not_needed route=not_needed "
          "stop=not_needed shortfall=- left=- ignored=0 suppressed=0\n");
    CK(th_rep(CORE_REP_ROLLED_BACK) == NULL); /* durable_upto = 0: the report waits for JD (§12.6) */
}
static void RV4_pos_import_stage_left_behind(void)
{
    core_recovery_in_t in = rin(1, 6, 2, M_IMPORT | M_STAGE, 0, 0);
    fresh_R(10000, &in);
    {
        const core_action_t *d = th_j(CORE_J_DECISION, CORE_D_TERMINAL);
        CK(d != NULL && d->j.left == (CORE_LEFT_IMAGE | CORE_LEFT_CONTAINER) && d->j.outcome == CORE_ROLLED_BACK);
    }
}
/* after RV-4 the rollback proceeds by core_step exactly as §8.2, §8.3, and the report waits for durability */
static void RV4_pos_rollback_continues_by_core_step(void)
{
    core_recovery_in_t in = rin(1, 11, 4, M_IMPORT | M_STAGE | M_START | M_SWITCH, 0, 0);
    fresh_R(10000, &in);
    CK(S(20000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0)) == CORE_OK);
    CK(S(30000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_PREV, 0, 0, 0)) == CORE_OK);
    CK(S(40000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0)) == CORE_OK);
    /* each resolved item writes its DONE (records 14, 15, 16, §8.2), then the terminal record 17 */
    CK(T->st.state == CORE_ROLLED_BACK && T->st.term_rec == 17);
    CK(strstr(T->last, "name=terminal outcome=ROLLED_BACK contain=done route=restored stop=graceful_done") != NULL);
    CK(S(50000, e_jd(17)) == CORE_OK);
    CK(th_rep(CORE_REP_ROLLED_BACK) != NULL);
}

/* ---------------------------------------------------------------- RV-5: WATCH and commit_lost_by_design */
static void RV5_pos_inflight_watch_rolled_back(void)
{
    core_manifest_t m = th_m1();
    core_recovery_in_t in;
    th_init_mirror();
    th_to_watch(&m); /* WATCH, next rec 12; the journal prefix holds records 1 … 11 */
    CK(T->st.state == CORE_WATCH);
    in = in_of(&T->st, T->st.next_rec - 1u);
    CK(in.intent_mask == (M_IMPORT | M_STAGE | M_START | M_SWITCH) && in.max_aid == 4);
    CK(fresh_R(2000000, &in) == CORE_OK);
    CK(T->st.state == CORE_ROLLBACK && th_note(CORE_N_RECOVERY));
    CK(th_eff(CORE_K_ROUTE_RESTORE) != NULL && th_eff(CORE_K_STOP_GRACEFUL) != NULL && th_eff(CORE_K_CONTAIN) != NULL);
}
static void RV5_pos_commit_lost_by_design_rolled_back(void)
{
    core_manifest_t m = th_m1();
    core_recovery_in_t in;
    uint32_t commit_rec;
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2120000);
    S(2120000, e_tick());
    CK(T->st.state == CORE_COMMITTED);
    commit_rec = T->st.term_rec;
    in = in_of(&T->st, commit_rec - 1u); /* the commit record (and everything after it) was not durable */
    in.intent_mask &= ~M_REMOVE;
    CK(fresh_R(3000000, &in) == CORE_OK);
    CK(T->st.state == CORE_ROLLBACK && th_eff(CORE_K_ROUTE_RESTORE) != NULL);
}
static void RV5_neg_commit_durable_no_action(void)
{
    core_manifest_t m = th_m1();
    core_recovery_in_t in;
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2120000);
    S(2120000, e_tick());
    in = in_of(&T->st, T->st.next_rec - 1u);
    in.has_terminal = 1; /* the commit record is in the prefix */
    CK(fresh_R(3000000, &in) == CORE_OK);
    CK(no_action());
}
static void RV5_pos_rollback_in_progress_recovered_with_reason_recovery(void)
{
    /* a DECISION rollback with another reason, no terminal record: has_recovery stays 0 */
    core_recovery_in_t in = rin(1, 10, 3, M_IMPORT | M_STAGE | M_START, 0, 0);
    fresh_R(10000, &in);
    CK(has_j(&T->out, CORE_J_DECISION, CORE_D_ROLLBACK, CORE_R_RECOVERY));
    CK(th_eff(CORE_K_STOP_GRACEFUL) != NULL);
}

/* ---------------------------------------------------------------- RV-6 (Q-50) */
static void RV6_pos_never_emits_forward_effects(void)
{
    uint32_t tx, m, term, rec, i, bad = 0;
    for (tx = 0; tx < 2u; tx++)
        for (m = 0; m < 32u; m++)
            for (term = 0; term < 2u; term++)
                for (rec = 0; rec < 2u; rec++) {
                    core_recovery_in_t in = rin(tx, 9, 4, m, term, rec);
                    if (fresh_R(10000, &in) != CORE_OK) {
                        bad++;
                        continue;
                    }
                    for (i = 0; i < T->out.n_act; i++) {
                        const core_action_t *a = &T->out.act[i];
                        if (a->cls == CORE_ACT_EFF && a->eff.kind < CORE_K_CONTAIN)
                            bad++;
                        if (a->cls == CORE_ACT_J && (a->j.type == CORE_J_INTENT ||
                                                     (a->j.type == CORE_J_DECISION &&
                                                      (a->j.name == CORE_D_PROMOTE || a->j.name == CORE_D_COMMIT))))
                            bad++;
                    }
                }
    CK(bad == 0);
}
static void RV6_neg_remove_previous_intent_sets_nothing(void)
{
    core_recovery_in_t in = rin(1, 3, 1, M_REMOVE, 0, 0);
    CK(fresh_R(10000, &in) == CORE_OK);
    CK(th_eff(CORE_K_REMOVE_PREVIOUS) == NULL && T->st.state == CORE_ROLLED_BACK);
    {
        const core_action_t *d = th_j(CORE_J_DECISION, CORE_D_ROLLBACK);
        CK(d != NULL && d->j.contain == CORE_CT_NOT_NEEDED && d->j.route == CORE_RT_NOT_NEEDED &&
           d->j.stop == CORE_SP_NOT_NEEDED && d->j.m1 == (int64_t)M_REMOVE);
    }
}

/* ---------------------------------------------------------------- RV-7: determinism and idempotence */
static void RV7_pos_rerun_on_own_output(void)
{
    /* C-16 (Q-57 (b); was "idempotent: no action"): recovery on the input extended by its own records yields nothing
     * when that output completed the recovery (terminal record), and otherwise re-issues exactly the same effect
     * kinds with no J record (nothing resolved yet) */
    uint32_t tx, m, term, rec, i, bad = 0, acted = 0, resumed = 0;
    for (tx = 0; tx < 2u; tx++)
        for (m = 0; m < 32u; m++)
            for (term = 0; term < 2u; term++)
                for (rec = 0; rec < 2u; rec++) {
                    core_recovery_in_t in = rin(tx, 9, 4, m, term, rec), x;
                    core_output_t o;
                    uint32_t k1[8], k2[8], n1 = 0, n2 = 0;
                    fresh_R(10000, &in);
                    o = T->out;
                    if (o.n_act)
                        acted++;
                    for (i = 0; i < o.n_act; i++)
                        if (o.act[i].cls == CORE_ACT_EFF && n1 < 8u)
                            k1[n1++] = o.act[i].eff.kind;
                    x = extend(&in, &o);
                    if (fresh_R(20000, &x) != CORE_OK) {
                        bad++;
                        continue;
                    }
                    if (x.has_terminal || !x.has_tx) {
                        if (!no_action())
                            bad++;
                        continue;
                    }
                    resumed++;
                    for (i = 0; i < T->out.n_act; i++) {
                        if (T->out.act[i].cls == CORE_ACT_EFF && n2 < 8u)
                            k2[n2++] = T->out.act[i].eff.kind;
                        if (T->out.act[i].cls == CORE_ACT_J)
                            bad++;
                    }
                    if (n1 != n2 || memcmp(k1, k2, n1 * sizeof k1[0]) != 0)
                        bad++;
                }
    CK(bad == 0);
    CK(acted == 64); /* has_tx = 1 and no terminal: 32 first recoveries and 32 recoveries in progress act */
    CK(resumed > 0);
}
static void RV7_neg_extension_without_recovery_flag_acts_again(void)
{
    core_recovery_in_t in = rin(1, 8, 3, M_IMPORT | M_STAGE | M_START, 0, 0), x;
    fresh_R(10000, &in);
    x = extend(&in, &T->out);
    x.has_recovery = 0; /* without the recovery DECISION the prefix is non-terminal again */
    CK(fresh_R(20000, &x) == CORE_OK && T->out.n_act > 0);
}
static void RV7_pos_deterministic(void)
{
    uint32_t m, bad = 0;
    static char a[16384];
    for (m = 0; m < 32u; m++) {
        core_recovery_in_t in = rin(1, 9, 4, m, 0, 0);
        core_state_t s1;
        fresh_R(10000, &in);
        s1 = T->st;
        memcpy(a, RT, sizeof a);
        fresh_R(10000, &in);
        if (strcmp(a, RT) != 0 || s1.state != T->st.state || s1.next_rec != T->st.next_rec ||
            s1.next_aid != T->st.next_aid || s1.step_count != T->st.step_count || s1.rb_contain != T->st.rb_contain ||
            s1.rb_route != T->st.rb_route || s1.rb_stop != T->st.rb_stop || s1.durable_upto != T->st.durable_upto ||
            s1.term_rec != T->st.term_rec)
            bad++;
    }
    CK(bad == 0);
}
static void RV7_neg_different_now_changes_only_deadlines(void)
{
    core_recovery_in_t in = rin(1, 8, 3, M_IMPORT | M_STAGE | M_START, 0, 0);
    fresh_R(10000, &in);
    CK(strstr(RT, "deadline=60000") != NULL);
    fresh_R(20000, &in);
    CK(strstr(RT, "deadline=70000") != NULL && strstr(RT, "name=recovery ref=8") != NULL);
}

/* ---------------------------------------------------------------- RV-10: a recovery in progress (C-16, Q-57 (b)) */
#define ALL4 (M_IMPORT | M_STAGE | M_START | M_SWITCH)
static core_snapshot_t rsnap(const core_recovery_in_t *in);
static int fresh_snap_R(int64_t now, const core_recovery_in_t *in);
static core_recovery_in_t inprog(uint32_t mask) { return rin(1, 15, 4, mask, 0, 1); }
/* the output is exactly these effects (kind, aid = first_aid + i) and no J record */
static int effs_only(uint32_t n, const uint32_t *kinds, uint32_t first_aid)
{
    uint32_t i, k = 0;
    if (T->rc != CORE_OK)
        return 0;
    for (i = 0; i < T->out.n_act; i++) {
        const core_action_t *a = &T->out.act[i];
        if (a->cls != CORE_ACT_EFF || k >= n || a->eff.kind != kinds[k] || a->eff.aid != first_aid + k ||
            a->eff.txid != 7u)
            return 0;
        k++;
    }
    return k == n;
}
static void RV10_pos_in_progress_reissues_contain_route_stop(void)
{
    static const uint32_t k[] = {CORE_K_CONTAIN, CORE_K_ROUTE_RESTORE, CORE_K_STOP_GRACEFUL};
    core_recovery_in_t in = inprog(ALL4);
    CK(fresh_R(10000, &in) == CORE_OK);
    CK(effs_only(3, k, 5));
    CK(T->st.state == CORE_ROLLBACK && T->out.n_trans == 1 && T->out.trans[0].from == CORE_IDLE &&
       T->out.trans[0].to == CORE_ROLLBACK);
    CK(T->st.next_rec == 16 && T->st.next_aid == 8 && T->st.rb_contain == CORE_CT_PENDING &&
       T->st.rb_route == CORE_RT_PENDING && T->st.rb_stop == CORE_SP_PENDING);
    CK_RT("EV 1 10000 RECOVER tx=7 last=15 aid=4 intents=import,stage,start,route_switch terminal=0 recovery=1 "
          "route_restore=- stop_graceful=- stop_forced=-\n"
          "ST 1 IDLE ROLLBACK\n"
          "AC 1 0 EFF kind=contain tx=7 aid=5 deadline=60000 arg=0\n"
          "AC 1 1 EFF kind=route_restore tx=7 aid=6 deadline=110000 arg=0\n"
          "AC 1 2 EFF kind=stop_graceful tx=7 aid=7 deadline=210000 arg=0\n");
}
static void RV10_pos_route_done_not_reissued(void)
{
    static const uint32_t k[] = {CORE_K_CONTAIN, CORE_K_STOP_GRACEFUL};
    core_recovery_in_t in = inprog(ALL4);
    in.route_restore = dn(CORE_RES_OK, CORE_CAUSE_NONE);
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(2, k, 5));
    CK(T->st.rb_route == CORE_RT_RESTORED && T->st.rb_stop == CORE_SP_PENDING);
}
static void RV10_neg_failed_route_never_retried(void)
{
    static const uint32_t k[] = {CORE_K_CONTAIN, CORE_K_STOP_GRACEFUL};
    core_recovery_in_t in = inprog(ALL4);
    in.route_restore = dn(CORE_RES_FAILED, CORE_CAUSE_ERROR); /* §8.2: the core never retries a route restore */
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(2, k, 5) && th_eff(CORE_K_ROUTE_RESTORE) == NULL);
    CK(T->st.rb_route == CORE_RT_FAILED && T->st.rb_route_cause == CORE_CAUSE_ERROR);
    in.route_restore = dn(CORE_RES_TIMEOUT, CORE_CAUSE_TIMEOUT);
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(2, k, 5) && T->st.rb_route == CORE_RT_TIMEOUT);
}
static void RV10_pos_graceful_done_not_reissued(void)
{
    static const uint32_t k[] = {CORE_K_CONTAIN, CORE_K_ROUTE_RESTORE};
    core_recovery_in_t in = inprog(ALL4);
    in.stop_graceful = dn(CORE_RES_OK, CORE_CAUSE_NONE);
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(2, k, 5));
    CK(T->st.rb_stop == CORE_SP_GRACEFUL_DONE && th_eff(CORE_K_STOP_GRACEFUL) == NULL);
}
static void RV10_pos_contain_always_reissued(void)
{
    static const uint32_t k[] = {CORE_K_CONTAIN};
    core_recovery_in_t in = inprog(ALL4);
    in.route_restore = dn(CORE_RES_OK, CORE_CAUSE_NONE);
    in.stop_graceful = dn(CORE_RES_OK, CORE_CAUSE_NONE);
    /* every item but contain resolved: contain is still re-issued and the rollback waits for it (not terminal) */
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(1, k, 5));
    CK(T->st.state == CORE_ROLLBACK && T->st.rb_contain == CORE_CT_PENDING && n_j(&T->out) == 0);
}
static void RV10_pos_failed_graceful_resumes_forced(void)
{
    static const uint32_t k[] = {CORE_K_CONTAIN, CORE_K_ROUTE_RESTORE, CORE_K_STOP_FORCED};
    uint32_t i;
    for (i = 0; i < 3u; i++) {
        core_recovery_in_t in = inprog(ALL4);
        in.stop_graceful = i == 0 ? dn(CORE_RES_TIMEOUT, CORE_CAUSE_TIMEOUT)
                                  : dn(CORE_RES_FAILED, i == 1 ? CORE_CAUSE_ERROR : CORE_CAUSE_MISMATCH);
        CK(fresh_R(10000, &in) == CORE_OK && effs_only(3, k, 5));
        CK(T->st.rb_stop == CORE_SP_FORCED_PENDING && th_eff(CORE_K_STOP_GRACEFUL) == NULL);
    }
    CK(strstr(RT, "AC 1 2 EFF kind=stop_forced tx=7 aid=7 deadline=60000 arg=0") != NULL);
}
static void RV10_pos_forced_done_resolves_stop(void)
{
    static const uint32_t k[] = {CORE_K_CONTAIN, CORE_K_ROUTE_RESTORE};
    core_recovery_in_t in = inprog(ALL4);
    in.stop_graceful = dn(CORE_RES_FAILED, CORE_CAUSE_MISMATCH);
    in.stop_forced = dn(CORE_RES_OK, CORE_CAUSE_NONE);
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(2, k, 5) && T->st.rb_stop == CORE_SP_DONE);
    in.stop_forced = dn(CORE_RES_FAILED, CORE_CAUSE_ERROR);
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(2, k, 5) && T->st.rb_stop == CORE_SP_FAILED &&
       T->st.rb_stop_cause == CORE_CAUSE_ERROR);
    in.stop_forced = dn(CORE_RES_TIMEOUT, CORE_CAUSE_TIMEOUT);
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(2, k, 5) && T->st.rb_stop == CORE_SP_TIMEOUT);
}
static void RV10_pos_start_only_contain_and_stop(void)
{
    static const uint32_t k[] = {CORE_K_CONTAIN, CORE_K_STOP_GRACEFUL};
    core_recovery_in_t in = inprog(M_IMPORT | M_STAGE | M_START);
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(2, k, 5) && T->st.rb_route == CORE_RT_NOT_NEEDED);
    in.route_restore = dn(CORE_RES_FAILED, CORE_CAUSE_ERROR); /* not applicable without a route_switch INTENT */
    CK(fresh_R(10000, &in) == CORE_OK && effs_only(2, k, 5) && T->st.rb_route == CORE_RT_NOT_NEEDED);
}
static void RV10_pos_nothing_pending_terminal_only(void)
{
    core_recovery_in_t in = inprog(M_IMPORT | M_STAGE);
    const core_action_t *t;
    CK(fresh_R(10000, &in) == CORE_OK && T->out.n_act == 1u && n_j(&T->out) == 1);
    t = th_j(CORE_J_DECISION, CORE_D_TERMINAL);
    CK(t != NULL && t->j.rec == 16 && t->j.outcome == CORE_ROLLED_BACK && t->j.contain == CORE_CT_NOT_NEEDED &&
       t->j.route == CORE_RT_NOT_NEEDED && t->j.stop == CORE_SP_NOT_NEEDED &&
       t->j.left == (CORE_LEFT_IMAGE | CORE_LEFT_CONTAINER));
    CK(T->st.state == CORE_ROLLED_BACK && T->out.n_trans == 2);
    CK(!has_j(&T->out, CORE_J_DECISION, CORE_D_ROLLBACK, CORE_NONE) && !th_note(CORE_N_RECOVERY));
}
static void RV10_pos_terminal_carries_journal_resolutions(void)
{
    core_recovery_in_t in = inprog(ALL4);
    const core_action_t *t;
    in.route_restore = dn(CORE_RES_FAILED, CORE_CAUSE_MISMATCH);
    in.stop_graceful = dn(CORE_RES_OK, CORE_CAUSE_NONE);
    CK(fresh_R(10000, &in) == CORE_OK && T->st.state == CORE_ROLLBACK);
    S(11000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    t = th_j(CORE_J_DECISION, CORE_D_TERMINAL);
    CK(t != NULL && t->j.outcome == CORE_ATTENTION && t->j.contain == CORE_CT_DONE && t->j.route == CORE_RT_FAILED &&
       t->j.route_short == CORE_CAUSE_MISMATCH && t->j.stop == CORE_SP_GRACEFUL_DONE &&
       t->j.stop_short == CORE_CAUSE_NONE && T->st.state == CORE_ATTENTION);
}
static void RV10_pos_commit_lost_by_design_interrupted(void)
{
    /* COMMITTED in the crashed process, commit record lost; the first recovery is killed after DONE contain */
    core_manifest_t m = th_m1();
    core_recovery_in_t in, x;
    uint32_t commit_rec, caid;
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2120000);
    S(2120000, e_tick());
    CK(T->st.state == CORE_COMMITTED);
    commit_rec = T->st.term_rec;
    in = in_of(&T->st, commit_rec - 1u);
    CK(fresh_R(3000000, &in) == CORE_OK && T->st.state == CORE_ROLLBACK && th_eff(CORE_K_CONTAIN) != NULL);
    caid = th_eff(CORE_K_CONTAIN)->eff.aid;
    x = extend(&in, &T->out);
    S(3001000, e_cmp(caid, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    CK(th_j(CORE_J_DONE, CORE_K_CONTAIN) != NULL);
    x.last_rec = th_j(CORE_J_DONE, CORE_K_CONTAIN)->j.rec;
    x.max_aid = caid; /* the DONE's aid; route_restore and stop_graceful aids were never journaled */
    CK(x.has_recovery == 1 && x.has_terminal == 0);
    {
        static const uint32_t k[] = {CORE_K_CONTAIN, CORE_K_ROUTE_RESTORE, CORE_K_STOP_GRACEFUL};
        CK(fresh_R(4000000, &x) == CORE_OK && effs_only(3, k, caid + 1u)); /* contain re-applied */
    }
}
static void RV10_neg_no_note_no_decision_no_forward_effect(void)
{
    uint32_t m, v, i, bad = 0, n = 0, r = 0;
    for (m = 0; m < 32u; m++)
        for (v = 0; v < 5u; v++) {
            core_recovery_in_t in = inprog(m);
            core_snapshot_t s;
            if (v == 1)
                in.route_restore = dn(CORE_RES_OK, CORE_CAUSE_NONE);
            if (v == 2)
                in.stop_graceful = dn(CORE_RES_TIMEOUT, CORE_CAUSE_TIMEOUT);
            if (v == 3) {
                in.stop_graceful = dn(CORE_RES_FAILED, CORE_CAUSE_ERROR);
                in.stop_forced = dn(CORE_RES_OK, CORE_CAUSE_NONE);
            }
            if (v == 4) {
                in.route_restore = dn(CORE_RES_FAILED, CORE_CAUSE_MISMATCH);
                in.stop_graceful = dn(CORE_RES_OK, CORE_CAUSE_NONE);
            }
            if (fresh_snap_R(10000, &in) != CORE_OK) {
                bad++;
                continue;
            }
            n++;
            for (i = 0; i < T->out.n_act; i++) {
                const core_action_t *a = &T->out.act[i];
                if (a->cls == CORE_ACT_EFF && a->eff.kind < CORE_K_CONTAIN) /* import, stage, start, switch, remove */
                    bad++;
                if (a->cls == CORE_ACT_J && !(a->j.type == CORE_J_DECISION && a->j.name == CORE_D_TERMINAL))
                    bad++; /* no NOTE recovery, no DECISION rollback, nothing else */
            }
            s = rsnap(&in);
            if (core_invariant(7, &s, &r) != CORE_INV_PASS)
                bad++;
        }
    CK(bad == 0 && n == 160);
}

/* ---- RV-7 convergence (BI-7 (2)): every crash point inside a recovery, chains of two further crashes ---- */
typedef struct {
    core_jrec_t r[64];
    uint32_t n;
} jlog_t;
static uint32_t CV_RUNS, CV_BAD;
static void jlog_add(jlog_t *L)
{
    uint32_t i;
    for (i = 0; i < T->out.n_act; i++)
        if (T->out.act[i].cls == CORE_ACT_J && L->n < 64u)
            L->r[L->n++] = T->out.act[i].j;
}
/* the J-28 facts of the journal: base (the prefix before the first recovery) + L->r[0 .. k) */
static core_recovery_in_t facts(const core_recovery_in_t *base, const jlog_t *L, uint32_t k)
{
    core_recovery_in_t x = *base;
    uint32_t i;
    for (i = 0; i < k; i++) {
        const core_jrec_t *j = &L->r[i];
        x.last_rec = j->rec;
        if ((j->type == CORE_J_INTENT || j->type == CORE_J_DONE) && j->aid > x.max_aid)
            x.max_aid = j->aid;
        if (j->type == CORE_J_DECISION && j->name == CORE_D_ROLLBACK) {
            x.has_recovery = j->reason == CORE_R_RECOVERY;
            memset(&x.route_restore, 0, sizeof x.route_restore);
            memset(&x.stop_graceful, 0, sizeof x.stop_graceful);
            memset(&x.stop_forced, 0, sizeof x.stop_forced);
        }
        if (j->type == CORE_J_DECISION &&
            (j->name == CORE_D_TERMINAL || j->name == CORE_D_COMMIT || j->name == CORE_D_REJECT))
            x.has_terminal = 1;
        if (j->type == CORE_J_DONE && j->name == CORE_K_ROUTE_RESTORE)
            x.route_restore = dn(j->result, j->cause);
        if (j->type == CORE_J_DONE && j->name == CORE_K_STOP_GRACEFUL)
            x.stop_graceful = dn(j->result, j->cause);
        if (j->type == CORE_J_DONE && j->name == CORE_K_STOP_FORCED)
            x.stop_forced = dn(j->result, j->cause);
    }
    return x;
}
/* the effects' completions: mode 0 every effect succeeds (one CMP per issued effect, 1 ms apart, in issue order);
 * mode 1 none (TICKs 10 s apart, every item times out). Runs to the terminal state; records appended to L. */
static void drive(jlog_t *L, int mode, int64_t now)
{
    uint32_t qk[32], qa[32], nq = 0, h = 0, guard = 0, i;
    for (;;) {
        for (i = 0; i < T->out.n_act; i++)
            if (T->out.act[i].cls == CORE_ACT_EFF && nq < 32u) {
                qk[nq] = T->out.act[i].eff.kind;
                qa[nq++] = T->out.act[i].eff.aid;
            }
        if (T->st.state != CORE_ROLLBACK || guard++ > 32u)
            return;
        if (mode == 0 && h < nq) {
            now += 1000;
            S(now, e_cmp(qa[h], qk[h], 1, CORE_BACKEND_PREV, 0, 0, 0));
            h++;
        } else {
            now += 10000000;
            S(now, e_tick());
        }
        jlog_add(L);
    }
}
static const core_jrec_t *last_terminal(const jlog_t *L)
{
    uint32_t i;
    for (i = L->n; i-- > 0;)
        if (L->r[i].type == CORE_J_DECISION && L->r[i].name == CORE_D_TERMINAL)
            return &L->r[i];
    return NULL;
}
static int same_result(const core_jrec_t *a, const core_jrec_t *b)
{
    return a && b && a->outcome == b->outcome && a->contain == b->contain && a->route == b->route &&
           a->stop == b->stop && a->route_short == b->route_short && a->stop_short == b->stop_short &&
           a->left == b->left;
}
static void resume_from(const core_recovery_in_t *base, const jlog_t *P, uint32_t k, int mode, int depth,
                        const core_jrec_t *ref, int64_t now)
{
    jlog_t L;
    core_recovery_in_t x = facts(base, P, k);
    uint32_t i, k2, ndec = 0;
    memcpy(L.r, P->r, k * sizeof L.r[0]);
    L.n = k;
    CV_RUNS++;
    th_init_mirror();
    if (R(now, &x) != CORE_OK) {
        CV_BAD++;
        return;
    }
    jlog_add(&L);
    drive(&L, mode, now);
    for (i = 0; i < L.n; i++)
        if (L.r[i].type == CORE_J_DECISION && L.r[i].name == CORE_D_ROLLBACK && L.r[i].reason == CORE_R_RECOVERY)
            ndec++;
    if (!same_result(last_terminal(&L), ref) || ndec != 1u)
        CV_BAD++;
    if (depth > 0)
        for (k2 = k + 1u; k2 < L.n; k2++)
            resume_from(base, &L, k2, mode, depth - 1, ref, now + 100000000);
}
static void RV7_pos_converges_every_crash_point(void)
{
    static const uint32_t masks[] = {ALL4, M_IMPORT | M_STAGE | M_START, M_IMPORT | M_STAGE,
                                     ALL4 | M_REMOVE, M_START | M_SWITCH};
    uint32_t mi, k, refs = 0;
    int mode;
    CV_RUNS = CV_BAD = 0;
    for (mi = 0; mi < sizeof masks / sizeof masks[0]; mi++)
        for (mode = 0; mode < 2; mode++) {
            core_recovery_in_t base = rin(1, 15, 4, masks[mi], 0, 0);
            jlog_t L0;
            const core_jrec_t *ref;
            core_jrec_t refc;
            L0.n = 0;
            th_init_mirror();
            R(10000, &base);
            jlog_add(&L0);
            drive(&L0, mode, 10000);
            ref = last_terminal(&L0);
            if (!ref) {
                CV_BAD++;
                continue;
            }
            refc = *ref;
            refs++;
            if (mode == 0 && (masks[mi] & M_START) && refc.outcome != CORE_ROLLED_BACK)
                CV_BAD++; /* the effects succeed: the uninterrupted recovery ends ROLLED_BACK */
            for (k = 0; k <= L0.n; k++) /* crash after k records (k = n: the completed recovery) */
                resume_from(&base, &L0, k, mode, 2, &refc, 50000000);
        }
    CK(refs == 10u);
    CK(CV_BAD == 0);
    CK(CV_RUNS > 100u);
    printf("     RV7 convergence: %u resumed recoveries (crash chains up to 3 deep), %u bad\n", CV_RUNS, CV_BAD);
}

/* ---------------------------------------------------------------- RV-8: errors */
static int unchanged_after(int rc)
{
    return rc == CORE_E_ARG && T->out.n_act == 0 && T->out.n_trans == 0 && T->st.step_count == 0 &&
           T->st.state == CORE_IDLE;
}
static void RV8_pos_null_arguments_e_arg(void)
{
    core_recovery_in_t in = rin(1, 2, 0, 0, 0, 0);
    th_init_mirror();
    memset(&T->out, 0, sizeof T->out);
    CK(core_recover(NULL, &in, 10000, &T->out) == CORE_E_ARG);
    CK(core_recover(&T->st, NULL, 10000, &T->out) == CORE_E_ARG);
    CK(core_recover(&T->st, &in, 10000, NULL) == CORE_E_ARG);
    CK(unchanged_after(CORE_E_ARG));
    {
        core_trace_t t; /* §14.1: the RECOVER line writer ignores a NULL trace or input (as core_trace_step) */
        RT[0] = '\0';
        core_trace_begin(&t, RT, sizeof RT);
        core_trace_recover(NULL, 1, 10000, &in, &T->out);
        core_trace_recover(&t, 1, 10000, NULL, &T->out);
        CK(strcmp(RT, "") == 0);
    }
}
static void RV8_neg_invalid_inputs_e_arg_state_unchanged(void)
{
    core_recovery_in_t base = rin(1, 2, 0, 0, 0, 0), in;
    int i;
    for (i = 0; i < 11; i++) {
        int64_t now = 10000;
        in = base;
        switch (i) {
        case 0: in.txid = 8; break;
        case 1: in.has_tx = 2; break;
        case 2: in.has_terminal = 2; break;
        case 3: in.has_recovery = 2; break;
        case 4: in.intent_mask = 32; break;
        case 5: in.last_rec = 0; break;
        case 6: in.last_rec = 0xFFFFFFF1u; break;
        case 7: in.max_aid = 0xFFFFFFF1u; break;
        case 8: now = -1; break;
        case 9: now = CORE_NOW_MAX_US + 1; break;
        default: in.has_tx = 0; in.intent_mask = 0x40u; break; /* mask checked even without a transaction */
        }
        CK(fresh_R(now, &in) == CORE_E_ARG);
        CK(unchanged_after(T->rc));
    }
    /* C-16: the rollback-kind DONE fields (RV-8) */
    for (i = 0; i < 6; i++) {
        in = rin(1, 9, 4, M_IMPORT | M_STAGE | M_START | M_SWITCH, 0, 1);
        switch (i) {
        case 0: in.route_restore.present = 2; break;
        case 1: in.stop_graceful = dn(CORE_RES_UNAVAILABLE, CORE_CAUSE_NONE); break;
        case 2: in.stop_forced = dn(7, CORE_CAUSE_NONE); break;
        case 3: in.route_restore = dn(CORE_RES_FAILED, CORE_CAUSE_CANDIDATE_CRASH); break;
        case 4: in.stop_graceful = dn(CORE_RES_FAILED, 9); break;
        default: in.stop_forced.present = 0xFFFFFFFFu; break;
        }
        CK(fresh_R(10000, &in) == CORE_E_ARG);
        CK(unchanged_after(T->rc));
    }
    /* now below the state's last_now_us */
    {
        core_profile_t p = th_mirror();
        core_config_t c = th_cfg();
        th_init_mirror();
        CK(core_init(&T->st, 7, 1, &p, &c, 5000) == CORE_OK);
        CK(R(4999, &base) == CORE_E_ARG && T->st.step_count == 0);
        CK(R(5000, &base) == CORE_OK);
    }
    /* not a fresh core_init state: a step already taken (a recovery, or a START) */
    fresh_R(10000, &base);
    CK(R(20000, &base) == CORE_E_ARG && T->st.step_count == 1);
    {
        core_manifest_t m = th_m1();
        th_init_mirror();
        th_to_check(&m);
        CK(R(20000, &base) == CORE_E_ARG && T->st.state == CORE_CHECK);
    }
}
static void RV8_pos_boundary_values_accepted(void)
{
    core_recovery_in_t in = rin(1, 0xFFFFFFF0u, 0xFFFFFFF0u, 31u, 0, 0);
    CK(fresh_R(CORE_NOW_MAX_US, &in) == CORE_OK);
    CK(T->st.state == CORE_ROLLBACK && T->st.next_aid == 0xFFFFFFF4u);
    in = rin(1, 0xFFFFFFF0u, 0xFFFFFFF0u, 31u, 0, 1); /* recovery in progress at the bounds: 3 aids */
    CK(fresh_R(CORE_NOW_MAX_US, &in) == CORE_OK && T->st.next_aid == 0xFFFFFFF4u && n_j(&T->out) == 0);
    in = rin(0, 0, 0, 0, 0, 0);
    in.txid = 99; /* without a transaction the txid is not compared */
    CK(fresh_R(10000, &in) == CORE_OK && no_action());
}

/* ---------------------------------------------------------------- BI-7 (SPEC §13) */
static core_state_t bi7_before;
static core_snapshot_t rsnap(const core_recovery_in_t *in)
{
    core_snapshot_t s;
    memset(&s, 0, sizeof s);
    s.before = &bi7_before;
    s.after = &T->st;
    s.now_us = T->now;
    s.output = &T->out;
    s.recovery = in;
    return s;
}
static int fresh_snap_R(int64_t now, const core_recovery_in_t *in)
{
    th_init_mirror();
    bi7_before = T->st;
    return R(now, in);
}
/* RV-4 "within §12.7" / T-66 (coverage-driven, written after the code): a configuration whose act_cap is below the
 * RV-4 sequence fails closed: E_CAPACITY, nothing emitted, state unchanged */
static void RV8_neg_capacity_e_capacity_state_unchanged(void)
{
    core_config_t c = th_cfg();
    core_profile_t p = th_mirror();
    core_recovery_in_t in = rin(1, 11, 4, M_START | M_SWITCH, 0, 0);
    core_state_t before;
    c.act_cap = 4; /* RV-4 needs 5: NOTE, DECISION, contain, route_restore, stop */
    th_init_cfg(&p, 1, &c);
    before = T->st;
    CK(R(10000, &in) == CORE_E_CAPACITY);
    CK(memcmp(&before, &T->st, sizeof before) == 0 && T->out.n_act == 0 && T->out.n_trans == 0);
    c.act_cap = 5; /* exactly enough */
    th_init_cfg(&p, 1, &c);
    CK(R(10000, &in) == CORE_OK && T->out.n_act == 5u && T->st.state == CORE_ROLLBACK);
}
static void BI7_pos_recovery_steps_pass_all_inputs(void)
{
    uint32_t tx, m, term, rec, bad = 0;
    for (tx = 0; tx < 2u; tx++)
        for (m = 0; m < 32u; m++)
            for (term = 0; term < 2u; term++)
                for (rec = 0; rec < 2u; rec++) {
                    core_recovery_in_t in = rin(tx, 9, 4, m, term, rec);
                    core_snapshot_t s;
                    uint32_t r = 99;
                    fresh_snap_R(10000, &in);
                    s = rsnap(&in);
                    if (core_invariant(7, &s, &r) != CORE_INV_PASS || r != CORE_IR_OK)
                        bad++;
                }
    CK(bad == 0);
    CK(strcmp(core_invariant_class(7), "CORE-EXECUTABLE") == 0);
}
static void BI7_neg_forged_output_mismatch(void)
{
    core_recovery_in_t in = rin(1, 11, 4, M_IMPORT | M_STAGE | M_START | M_SWITCH, 0, 0);
    core_snapshot_t s;
    core_output_t keep;
    uint32_t r = 0, i;
    fresh_snap_R(10000, &in);
    if (T->out.n_act != 5u) { /* the RV-4 sequence: NOTE, DECISION, contain, route_restore, stop */
        CK(T->out.n_act == 5u);
        return;
    }
    keep = T->out;
    /* (a) the route restore removed */
    for (i = 3; i + 1u < T->out.n_act; i++)
        T->out.act[i] = T->out.act[i + 1u];
    T->out.n_act--;
    s = rsnap(&in);
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    /* (b) a remove_previous effect added (Q-50) */
    T->out = keep;
    T->out.act[T->out.n_act] = T->out.act[T->out.n_act - 1u];
    T->out.act[T->out.n_act].eff.kind = CORE_K_REMOVE_PREVIOUS;
    T->out.n_act++;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    /* (c) the NOTE ref is not last_rec */
    T->out = keep;
    T->out.act[0].j.ref = 3;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    /* (d) a terminal input with a non-empty output */
    in.has_terminal = 1;
    T->out = keep;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
}
/* BI-7 (1) field by field (coverage-driven, written after the evaluator): each forged field of an otherwise correct
 * RV-4 output fails RECOVERY_MISMATCH; the forgeries keep (2) satisfied */
static void BI7_neg_each_field_forged_mismatch(void)
{
    core_recovery_in_t in = rin(1, 11, 4, M_START | M_SWITCH, 0, 0);
    core_recovery_in_t in0 = rin(1, 11, 4, M_IMPORT, 0, 0);
    core_snapshot_t s;
    core_output_t keep;
    uint32_t r = 0;
    fresh_snap_R(10000, &in);
    if (T->out.n_act != 5u) {
        CK(T->out.n_act == 5u);
        return;
    }
    keep = T->out;
    s = rsnap(&in);
    CK(core_invariant(7, &s, &r) == CORE_INV_PASS && r == CORE_IR_OK);
    T->out.n_act = CORE_ACT_CAP_MAX + 1u; /* an output count above the capacity */
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out = keep;
    T->out.act[1].j.m3 = 1; /* DECISION rollback m3 not 0 */
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out = keep;
    T->out.act[1].j.route = CORE_RT_NOT_NEEDED; /* route not pending despite a route_switch INTENT */
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out = keep;
    T->out.act[2].eff.aid = 4; /* contain aid not max_aid + 1 */
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out = keep;
    T->out.act[3].eff.kind = CORE_K_STOP_GRACEFUL; /* route_restore replaced */
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out = keep;
    T->out.act[4].eff.aid = 5; /* stop aid not max_aid + 3 */
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    /* nothing pending: NOTE, DECISION rollback, DECISION terminal ROLLED_BACK */
    fresh_snap_R(10000, &in0);
    if (T->out.n_act != 3u) {
        CK(T->out.n_act == 3u);
        return;
    }
    s = rsnap(&in0);
    CK(core_invariant(7, &s, &r) == CORE_INV_PASS);
    T->out.act[2].j.outcome = CORE_ATTENTION; /* terminal outcome not ROLLED_BACK */
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
}
static void BI7_neg_forged_output_not_idempotent(void)
{
    /* C-16 (BI-7 restated): a recovery in progress whose output holds a NOTE recovery or a DECISION rollback writes a
     * second recovery record sequence (was: a first recovery without its DECISION) */
    core_recovery_in_t in = rin(1, 11, 4, M_IMPORT | M_STAGE | M_START | M_SWITCH, 0, 1);
    core_recovery_in_t first = rin(1, 11, 4, M_IMPORT | M_STAGE | M_START | M_SWITCH, 0, 0);
    core_output_t keep;
    core_snapshot_t s;
    uint32_t r = 0, i;
    fresh_snap_R(10000, &first);
    keep = T->out; /* NOTE, DECISION rollback, 3 effects */
    fresh_snap_R(10000, &in);
    if (T->out.n_act != 3u || keep.n_act != 5u) {
        CK(T->out.n_act == 3u && keep.n_act == 5u);
        return;
    }
    s = rsnap(&in);
    CK(core_invariant(7, &s, &r) == CORE_INV_PASS);
    for (i = 3; i-- > 0;) /* prepend the NOTE recovery */
        T->out.act[i + 1u] = T->out.act[i];
    T->out.act[0] = keep.act[0];
    T->out.act[0].j.rec = 12;
    T->out.n_act = 4;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_NOT_IDEMPOTENT);
    T->out.act[0] = keep.act[1]; /* a DECISION rollback instead */
    T->out.act[0].j.rec = 12;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_NOT_IDEMPOTENT);
}
/* C-17, coverage-driven (written after the code): a forged RV-10 re-issue set is RECOVERY_MISMATCH */
static void BI7_neg_in_progress_forged_reissue_mismatch(void)
{
    core_recovery_in_t in = rin(1, 11, 4, M_IMPORT | M_STAGE | M_START | M_SWITCH, 0, 1);
    core_recovery_in_t np = rin(1, 11, 4, M_IMPORT | M_STAGE | M_SWITCH, 0, 1);
    core_snapshot_t s;
    uint32_t r = 0;
    /* the re-issue set: an effect's aid, an effect's kind, an effect dropped, the state after */
    fresh_snap_R(10000, &in);
    s = rsnap(&in);
    CK(core_invariant(7, &s, &r) == CORE_INV_PASS);
    T->out.act[1].eff.aid++;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out.act[1].eff.aid--;
    T->out.act[2].eff.kind = CORE_K_STOP_FORCED;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out.act[2].eff.kind = CORE_K_STOP_GRACEFUL;
    T->out.n_act = 2;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out.n_act = 3;
    T->st.rb_route = CORE_RT_RESTORED;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    /* nothing pending (route resolved, no start): the terminal record's outcome and shortfall */
    np.route_restore = dn(CORE_RES_FAILED, CORE_CAUSE_MISMATCH);
    fresh_snap_R(10000, &np);
    s = rsnap(&np);
    CK(T->out.n_act == 1u && T->st.state == CORE_ATTENTION && core_invariant(7, &s, &r) == CORE_INV_PASS);
    T->out.act[0].j.outcome = CORE_ROLLED_BACK;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out.act[0].j.outcome = CORE_ATTENTION;
    T->out.act[0].j.route_short = CORE_CAUSE_ERROR;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
    T->out.act[0].j.route_short = CORE_CAUSE_MISMATCH;
    T->out.act[0].j.rec = 13;
    CK(core_invariant(7, &s, &r) == CORE_INV_FAIL && r == CORE_IR_RECOVERY_MISMATCH);
}
static void BI7_neg_no_recovery_input_not_evaluable(void)
{
    core_manifest_t m = th_m1();
    core_snapshot_t s;
    core_state_t before;
    core_event_t ev = e_start(&m);
    core_recovery_in_t in = rin(1, 2, 0, 0, 0, 0);
    uint32_t r = 0;
    th_init_mirror();
    before = T->st;
    S(1000, ev);
    memset(&s, 0, sizeof s);
    s.before = &before;
    s.after = &T->st;
    s.event = &ev;
    s.now_us = 1000;
    s.output = &T->out;
    CK(core_invariant(7, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_NO_RECOVERY);
    s.recovery = &in;
    s.output = NULL;
    CK(core_invariant(7, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_NO_STEP);
}

static const th_case_t cases[] = {
    {"RV2_pos_empty_journal_no_action", RV2_pos_empty_journal_no_action},
    {"RV2_pos_terminal_record_no_action", RV2_pos_terminal_record_no_action},
    {"RV2_pos_completed_recovery_no_action", RV2_pos_completed_recovery_no_action},
    {"RV2_neg_non_terminal_transaction_acts", RV2_neg_non_terminal_transaction_acts},
    {"RV4_pos_start_intent_only_note_decision_contain_stop", RV4_pos_start_intent_only_note_decision_contain_stop},
    {"RV4_neg_start_only_no_route_restore", RV4_neg_start_only_no_route_restore},
    {"RV4_pos_route_switch_and_start_restore_and_stop", RV4_pos_route_switch_and_start_restore_and_stop},
    {"RV4_neg_no_start_no_contain_no_stop", RV4_neg_no_start_no_contain_no_stop},
    {"RV4_pos_no_intent_rolled_back_at_once", RV4_pos_no_intent_rolled_back_at_once},
    {"RV4_pos_import_stage_left_behind", RV4_pos_import_stage_left_behind},
    {"RV4_pos_rollback_continues_by_core_step", RV4_pos_rollback_continues_by_core_step},
    {"RV5_pos_inflight_watch_rolled_back", RV5_pos_inflight_watch_rolled_back},
    {"RV5_pos_commit_lost_by_design_rolled_back", RV5_pos_commit_lost_by_design_rolled_back},
    {"RV5_neg_commit_durable_no_action", RV5_neg_commit_durable_no_action},
    {"RV5_pos_rollback_in_progress_recovered_with_reason_recovery",
     RV5_pos_rollback_in_progress_recovered_with_reason_recovery},
    {"RV6_pos_never_emits_forward_effects", RV6_pos_never_emits_forward_effects},
    {"RV6_neg_remove_previous_intent_sets_nothing", RV6_neg_remove_previous_intent_sets_nothing},
    {"RV7_pos_rerun_on_own_output", RV7_pos_rerun_on_own_output},
    {"RV7_neg_extension_without_recovery_flag_acts_again", RV7_neg_extension_without_recovery_flag_acts_again},
    {"RV7_pos_deterministic", RV7_pos_deterministic},
    {"RV7_neg_different_now_changes_only_deadlines", RV7_neg_different_now_changes_only_deadlines},
    {"RV10_pos_in_progress_reissues_contain_route_stop", RV10_pos_in_progress_reissues_contain_route_stop},
    {"RV10_pos_route_done_not_reissued", RV10_pos_route_done_not_reissued},
    {"RV10_neg_failed_route_never_retried", RV10_neg_failed_route_never_retried},
    {"RV10_pos_graceful_done_not_reissued", RV10_pos_graceful_done_not_reissued},
    {"RV10_pos_contain_always_reissued", RV10_pos_contain_always_reissued},
    {"RV10_pos_failed_graceful_resumes_forced", RV10_pos_failed_graceful_resumes_forced},
    {"RV10_pos_forced_done_resolves_stop", RV10_pos_forced_done_resolves_stop},
    {"RV10_pos_start_only_contain_and_stop", RV10_pos_start_only_contain_and_stop},
    {"RV10_pos_nothing_pending_terminal_only", RV10_pos_nothing_pending_terminal_only},
    {"RV10_pos_terminal_carries_journal_resolutions", RV10_pos_terminal_carries_journal_resolutions},
    {"RV10_pos_commit_lost_by_design_interrupted", RV10_pos_commit_lost_by_design_interrupted},
    {"RV10_neg_no_note_no_decision_no_forward_effect", RV10_neg_no_note_no_decision_no_forward_effect},
    {"RV7_pos_converges_every_crash_point", RV7_pos_converges_every_crash_point},
    {"RV8_pos_null_arguments_e_arg", RV8_pos_null_arguments_e_arg},
    {"RV8_neg_invalid_inputs_e_arg_state_unchanged", RV8_neg_invalid_inputs_e_arg_state_unchanged},
    {"RV8_pos_boundary_values_accepted", RV8_pos_boundary_values_accepted},
    {"RV8_neg_capacity_e_capacity_state_unchanged", RV8_neg_capacity_e_capacity_state_unchanged},
    {"BI7_pos_recovery_steps_pass_all_inputs", BI7_pos_recovery_steps_pass_all_inputs},
    {"BI7_neg_forged_output_mismatch", BI7_neg_forged_output_mismatch},
    {"BI7_neg_each_field_forged_mismatch", BI7_neg_each_field_forged_mismatch},
    {"BI7_neg_forged_output_not_idempotent", BI7_neg_forged_output_not_idempotent},
    {"BI7_neg_in_progress_forged_reissue_mismatch", BI7_neg_in_progress_forged_reissue_mismatch},
    {"BI7_neg_no_recovery_input_not_evaluable", BI7_neg_no_recovery_input_not_evaluable},
};

int main(void) { return th_run("test_core_recover", cases, sizeof cases / sizeof cases[0]); }
