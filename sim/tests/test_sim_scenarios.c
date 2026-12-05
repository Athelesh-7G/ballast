/* sim/tests/test_sim_scenarios.c: the plan §15 scenarios and the §9.2 faults that docs/SIM_SPEC.md §8 / §9 mark
 * covered-in-sim or sim-injectable, one named test per row. Each row runs seeds 1 … SC_SEEDS (50; the outcome must
 * not depend on the seed, PROMPT 19-B R3) and checks: the run ends normally (S-30), invariant FAIL = 0 (S-33), the end state and the
 * decision records the SPEC rows give, and, where S-34 applies, the reaction window on the simulated clock
 * (simulated clock, not a QNX measurement). Expected outcomes come from docs/SPEC.md §6 rows, not from the code.
 * Run from the repository root. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "sim.h"
#include "th.h"

static sim_t SIM;
static char TR[1 << 23];
static core_manifest_t MAN[SIM_MF_COUNT];
static int man_loaded;
static sim_result_t R;

#define ANY_TERMINAL 0xFFFFu
#define WIN_NONE 0u    /* no reaction window in this scenario */
#define WIN_OK 1u      /* both instants inside their plan §9.2 windows */
#define WIN_OUTSIDE 2u /* checked and outside (documented: SPEC_QUESTIONS Q-42) */

typedef struct {
    const char *id;
    uint32_t policy;
    const char *crash, *crash_kind; /* NULL: the scenario's own crash setting */
    uint32_t state;                 /* expected end state (or the state at the crash), ANY_TERMINAL */
    const char *need[3];            /* substrings that must appear in the trace */
    const char *absent;             /* a substring that must not appear */
    uint32_t win;
    int end_prev;                   /* 1: the world ends with PREV routed and the candidate stopped */
    int crashed;                    /* 1: a crash point was reached and recovery ran */
    uint32_t jstatus;               /* expected reader status at the end (J_ST_CLEAN unless a power loss) */
} row_t;

#define FULL CORE_POLICY_FULL
#define RONLY CORE_POLICY_READINESS_ONLY
static const row_t ROWS[] = {
    /* plan §15 scenarios (SIM_SPEC §8) */
    {"1", FULL, NULL, NULL, CORE_COMMITTED, {"name=commit", "what=committed", NULL}, "name=rollback", WIN_NONE, 0, 0, J_ST_CLEAN},
    {"2", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=candidate_crash", "what=rolled_back", NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"3", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=readiness_timeout", NULL, NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"4", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_fail", NULL, NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"5", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_fail", "what=rolled_back", NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"6", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_fail", NULL, NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"7", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_unavailable", "type=HOLD name=unknown", NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"8", FULL, NULL, NULL, CORE_COMMITTED, {"name=commit", NULL, NULL}, "\nRC ", WIN_NONE, 0, 0, J_ST_CLEAN},
    {"8", FULL, "CP-6", "kill", CORE_PROMOTE, {"\nRC crash=CP-6 kind=kill ", "\nRC q39_default ", NULL}, NULL, WIN_NONE, 1, 1, J_ST_CLEAN},
    {"8", FULL, "CP-7", "kill", CORE_PROMOTE, {"\nRC crash=CP-7 kind=kill ", "\nRC q39_default ", NULL}, NULL, WIN_NONE, 1, 1, J_ST_CLEAN},
    {"9", FULL, NULL, NULL, CORE_ROLLED_BACK, {" WATCH ROLLBACK\n", "kind=route_restore", NULL}, "name=commit", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"10", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_fail", NULL, NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"10", RONLY, NULL, NULL, CORE_COMMITTED, {"name=promote", "name=commit", "policy=readiness_only"}, "name=rollback", WIN_NONE, 0, 0, J_ST_CLEAN},
    {"11", FULL, NULL, NULL, CORE_REJECTED, {"reason=digest_mismatch", "what=rejected", NULL}, "EFF kind=import", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"11-target", FULL, NULL, NULL, CORE_REJECTED, {"reason=target_mismatch", NULL, NULL}, "EFF kind=import", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"11-version", FULL, NULL, NULL, CORE_REJECTED, {"reason=running_version_mismatch", NULL, NULL}, "EFF kind=import", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"12-cpu3", FULL, NULL, NULL, CORE_COMMITTED, {"name=promote", " f1=1/1/20", "name=commit"}, "name=rollback", WIN_NONE, 0, 0, J_ST_CLEAN},
    {"12-cpu1", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_fail", NULL, NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"13", FULL, NULL, NULL, CORE_ROLLED_BACK, {"name=precondition_changed", "reason=mode_not_allowed", "reason=precondition_timeout"}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    /* plan §9.2 faults (SIM_SPEC §9) */
    {"F-01", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=import_failed", " import_fail\n", NULL}, "EFF kind=stage", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-02", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=stage_failed", " stage_fail\n", NULL}, "EFF kind=start", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-03", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=candidate_crash", NULL, NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-04", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=readiness_timeout", NULL, NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-05a", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=protected_evidence_unknown", "\nM hb_stop:0 ", NULL}, "name=promote", WIN_OK, 1, 0, J_ST_CLEAN},
    {"F-05a-watch", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=protected_evidence_unknown", " WATCH ROLLBACK\n", NULL}, "name=commit", WIN_OK, 1, 0, J_ST_CLEAN},
    {"F-05b", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=protected_evidence_unknown", "\nM hb_stop:0 ", NULL}, "name=promote", WIN_OK, 1, 0, J_ST_CLEAN},
    {"F-05b-watch", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=protected_evidence_unknown", " WATCH ROLLBACK\n", NULL}, "name=commit", WIN_OK, 1, 0, J_ST_CLEAN},
    {"F-06", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=protected_evidence_unknown", " hb_freeze:0", NULL}, "name=promote", WIN_OK, 1, 0, J_ST_CLEAN},
    {"F-06-mirror", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=protected_evidence_unknown", " hb_freeze:0", NULL}, "name=promote", WIN_OK, 1, 0, J_ST_CLEAN},
    {"F-06b", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=watch_evidence_unavailable", " alive_stop", " WATCH ROLLBACK\n"}, "name=commit", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-06c", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=offcpu_protected_unknown", "type=HOLD name=unknown", NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-06c-watch", FULL, NULL, NULL, CORE_COMMITTED, {"type=NOTE name=offcpu_not_pass", "name=commit", NULL}, "name=rollback", WIN_NONE, 0, 0, J_ST_CLEAN},
    {"F-07", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_fail", NULL, NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-08", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_fail", NULL, NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-09", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=route_switch_failed", "type=HOLD name=route_switch_failed", " switch_fail\n"}, "name=commit", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-10", FULL, NULL, NULL, CORE_PROMOTE, {"\nRC crash=CP-6 kind=kill ", "\nRC q39_default ", NULL}, NULL, WIN_NONE, 1, 1, J_ST_CLEAN},
    {"F-10", FULL, "CP-5", "kill", CORE_PROMOTE, {"\nRC crash=CP-5 kind=kill ", "\nRC q39_default ", NULL}, NULL, WIN_NONE, 1, 1, J_ST_CLEAN},
    {"F-10", FULL, "CP-7", "kill", CORE_PROMOTE, {"\nRC crash=CP-7 kind=kill ", "\nRC q39_default ", NULL}, NULL, WIN_NONE, 1, 1, J_ST_CLEAN},
    {"F-11", FULL, NULL, NULL, CORE_ROLLED_BACK, {" WATCH ROLLBACK\n", "reason=evidence_fail", NULL}, "name=commit", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-12", FULL, NULL, NULL, CORE_WATCH, {"\nRC crash=CP-8 kind=kill ", "\nRC q39_default ", NULL}, NULL, WIN_NONE, 1, 1, J_ST_CLEAN},
    {"F-13", FULL, NULL, NULL, CORE_ROLLED_BACK, {" ignore_stop\n", "EFF kind=stop_forced", NULL}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-14", FULL, NULL, NULL, CORE_ATTENTION, {"outcome=ATTENTION", "route_not_restored", " restore_fail\n"}, "name=commit", WIN_NONE, 0, 0, J_ST_CLEAN},
    {"F-17", FULL, NULL, NULL, CORE_PROMOTE, {"\nRC crash=CP-5 kind=power ", "status=TORN", NULL}, NULL, WIN_NONE, 1, 1, J_ST_TORN},
    {"F-18", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=action_timeout", " hang:import\n", NULL}, "EFF kind=stage", WIN_NONE, 1, 0, J_ST_CLEAN},
    /* SPEC T-05/T-06: a CHECK hold ends with DECISION check_passed; no precondition_restored NOTE (that is T-12/T-32) */
    {"F-19-check", FULL, NULL, NULL, CORE_COMMITTED, {"type=HOLD name=precondition what=- fn=- reason=mode_not_allowed", "type=DECISION name=check_passed", "name=commit"}, "name=precondition_restored", WIN_NONE, 0, 0, J_ST_CLEAN},
    {"F-19b", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=mode_changed_at_switch", " mode_at_switch\n", "kind=route_restore"}, "name=commit", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"F-20", FULL, NULL, NULL, CORE_WATCH, {"\nRC crash=CP-8 kind=power ", "cross_boot=1", NULL}, NULL, WIN_NONE, 1, 1, J_ST_CLEAN},
    {"F-21-alive", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_unavailable", "\nM never:candidate_alive ", NULL}, "name=promote", WIN_OK, 1, 0, J_ST_CLEAN},
    {"F-21-priority", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=evidence_unavailable", "\nM never:candidate_priority ", NULL}, "name=promote", WIN_OK, 1, 0, J_ST_CLEAN},
    {"F-21-lka", FULL, NULL, NULL, CORE_ROLLED_BACK, {"reason=protected_evidence_unknown", "\nM never:lka_steer ", NULL}, "name=promote", WIN_OUTSIDE, 1, 0, J_ST_CLEAN},
    /* journal faults (SIM_SPEC S-18, S-27) */
    {"jfail", FULL, NULL, NULL, ANY_TERMINAL, {"reason=journal_failed", " jfail@", "name=report_blocked"}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    {"jstall", FULL, NULL, NULL, ANY_TERMINAL, {"reason=journal_timeout", " jstall@", "name=report_blocked"}, "name=promote", WIN_NONE, 1, 0, J_ST_CLEAN},
    /* plan §9.2 F-19 in START: SPEC T-11 HOLD at the START boundary (the start effect is never issued, previous
     * serving), T-13 ROLLBACK precondition_timeout */
    {"F-19-start", FULL, NULL, NULL, CORE_ROLLED_BACK, {"type=HOLD name=precondition_changed what=- fn=- reason=mode_not_allowed", "reason=precondition_timeout", " START ROLLBACK\n"}, "EFF kind=start ", WIN_NONE, 1, 0, J_ST_CLEAN},
    /* plan §9.2 F-19 in VALIDATE: SPEC T-31 HOLD at the VALIDATE->PROMOTE boundary (no switch, previous serving),
     * T-33 ROLLBACK precondition_timeout */
    {"F-19-validate", FULL, NULL, NULL, CORE_ROLLED_BACK, {"type=HOLD name=precondition_changed what=- fn=- reason=mode_not_allowed", "reason=precondition_timeout", " VALIDATE ROLLBACK\n"}, "EFF kind=route_switch ", WIN_NONE, 1, 0, J_ST_CLEAN},
};

static int load_manifests(void)
{
    static uint8_t buf[8192];
    char path[256];
    size_t len;
    uint32_t i;
    FILE *f;
    if (man_loaded)
        return 1;
    for (i = 0; i < SIM_MF_COUNT; i++) {
        snprintf(path, sizeof path, "sim/manifests/%s", sim_manifest_file[i]);
        f = fopen(path, "rb");
        if (!f)
            return 0;
        len = fread(buf, 1, sizeof buf, f);
        fclose(f);
        if (sim_load_manifest(buf, len, &MAN[i]) != MF_OK)
            return 0;
    }
    man_loaded = 1;
    return 1;
}

static int needs(const row_t *w, const char *s)
{
    int k;
    for (k = 0; k < 3; k++)
        if (w->need[k] && strcmp(w->need[k], s) == 0)
            return 1;
    return 0;
}

#define SC_SEEDS 50u /* seeds per row (PROMPT 19-B R3: at least 50) */
static int is_terminal(uint32_t s)
{
    return s == CORE_COMMITTED || s == CORE_REJECTED || s == CORE_ROLLED_BACK || s == CORE_ATTENTION;
}

static void check_row(size_t i)
{
    const row_t *w = &ROWS[i];
    uint64_t seed;
    for (seed = 1; seed <= SC_SEEDS; seed++) {
        sim_setup_t su;
        int k, rc, failed_before = th_test_failed;
        th_test_failed = 0;
        CK(load_manifests());
        CK(sim_scenario(w->id, &su));
        if (w->crash)
            CK(sim_crash_parse(w->crash, w->crash_kind, &su.crash));
        rc = sim_run(&SIM, w->id, &su, MAN, seed, w->policy, TR, sizeof TR, &R);
        if (rc != SIM_OK)
            printf("    %s seed %" PRIu64 ": %s\n", w->id, seed, sim_err_name(rc));
        CK(rc == SIM_OK);
        CK(R.inv_fail == 0u);
        if (w->state == ANY_TERMINAL)
            CK(is_terminal(R.state));
        else
            CK(R.state == w->state);
        CK(R.crashed == (uint32_t)w->crashed);
        if (!w->crashed) /* T-58: a terminal record that never becomes durable is NOTE report_blocked, not REPORT */
            CK(R.reported == (needs(w, "name=report_blocked") ? 0u : 1u));
        for (k = 0; k < 3; k++)
            if (w->need[k])
                CK(strstr(TR, w->need[k]) != NULL);
        if (w->absent)
            CK(strstr(TR, w->absent) == NULL);
        CK(R.win.checked == (w->win != WIN_NONE));
        if (w->win == WIN_OK)
            CK(R.win.ok == 1u);
        if (w->win == WIN_OUTSIDE)
            CK(R.win.ok == 0u);
        if (w->win != WIN_NONE)
            CK(strstr(TR, "simulated clock, not a QNX measurement") != NULL);
        if (w->end_prev)
            CK(R.end_backend == SIM_BE_PREV && R.end_running == 0u);
        CK(R.jstatus == w->jstatus);
        if (strcmp(w->id, "6") == 0) /* recovery: the protected functions back within budget in the 1 s tail */
            CK(R.tail_windows > 0u && R.tail_over_budget == 0u);
        if (th_test_failed)
            printf("    ^ %s seed %" PRIu64 " end=%s\n", w->id, seed, core_state_name(R.state));
        th_test_failed = th_test_failed || failed_before;
    }
}

#define ROW(name, i) static void name(void) { check_row(i); }
ROW(SC_1_clean_rollout, 0)
ROW(SC_2_candidate_crash_at_start, 1)
ROW(SC_3_readiness_fails, 2)
ROW(SC_4_declared_interference, 3)
ROW(SC_5_automatic_rollback, 4)
ROW(SC_6_recovery_within_budget_in_tail, 5)
ROW(SC_7_unknown_blocks_promotion, 6)
ROW(SC_8_clean_without_crash, 7)
ROW(SC_8_crash_cp6_kill, 8)
ROW(SC_8_crash_cp7_kill, 9)
ROW(SC_9_post_promotion_failure, 10)
ROW(SC_10_full_rolls_back, 11)
ROW(SC_10_readiness_only_commits, 12)
ROW(SC_11_tampered_digest_rejected, 13)
ROW(SC_11_wrong_target_rejected, 14)
ROW(SC_11_wrong_running_version_rejected, 15)
ROW(SC_12_cpu3_promoted_with_cost, 16)
ROW(SC_12_cpu1_rolled_back, 17)
ROW(SC_13_mode_changes_in_validate, 18)
ROW(F01_import_fails, 19)
ROW(F02_stage_fails, 20)
ROW(F03_crash_on_start, 21)
ROW(F04_readiness_never, 22)
ROW(F05a_lka_heartbeat_stops_validate, 23)
ROW(F05a_lka_heartbeat_stops_watch, 24)
ROW(F05b_mirror_heartbeat_stops_validate, 25)
ROW(F05b_mirror_heartbeat_stops_watch, 26)
ROW(F06_frozen_timestamps_lka, 27)
ROW(F06_frozen_timestamps_mirror, 28)
ROW(F06b_alive_stops_in_watch, 29)
ROW(F06c_offcpu_silent_validate, 30)
ROW(F06c_offcpu_silent_watch_note_only, 31)
ROW(F07_warning_crossing, 32)
ROW(F08_deadline_misses, 33)
ROW(F09_route_switch_fails, 34)
ROW(F10_killed_cp6, 35)
ROW(F10_killed_cp5, 36)
ROW(F10_killed_cp7, 37)
ROW(F11_fails_after_promotion, 38)
ROW(F12_killed_cp8, 39)
ROW(F13_ignores_stop, 40)
ROW(F14_route_restore_fails, 41)
ROW(F17_torn_tail, 42)
ROW(F18_qcmctl_hangs, 43)
ROW(F19_check_hold_ends_with_check_passed, 44)
ROW(F19_start_mode_not_allowed_holds_then_times_out, 52)
ROW(F19_validate_mode_not_allowed_holds_then_times_out, 53)
ROW(F19b_mode_change_at_switch, 45)
ROW(F20_guest_reboot_cross_boot, 46)
ROW(F21_never_alive, 47)
ROW(F21_never_priority, 48)
ROW(F21_never_lka_window_outside, 49)
ROW(J_write_fails, 50)
ROW(J_sync_stalls, 51)

/* ---- SIM_SPEC §9 F-21 clarified window (SPEC_QUESTIONS Q-43, P-B2-1 (a) accepted, PLAN_REVISION_LIST row 24) ----
 * A protected heartbeat silent from the supervisor's start (lka_steer, t_sub = core_init): UNKNOWN in the plan window
 * [t_sub + max_age, +5 ms] (unchanged), DECISION rollback in [L, L + 5 ms] with L = max(t_sub + reaction, VALIDATE
 * entry). The window is not widened and the core is not changed to meet it (PROMPT 19-D ADDENDUM); a miss is
 * printed with the scenario, seed, both instants and the bounds, and the test fails. Simulated clock (S-34). */
static int clar_ok(int64_t t0, int64_t reaction, int64_t ventry, int64_t decision)
{
    int64_t lo = t0 + reaction > ventry ? t0 + reaction : ventry;
    return decision >= lo && decision <= lo + SIM_WINDOW_US;
}
/* the simulated time of the step whose ST line is "<from> VALIDATE" (-1: not found) */
static int64_t validate_entry_us(const char *tr)
{
    const char *p = strstr(tr, " START VALIDATE\n"), *q;
    char key[32];
    long long step, t;
    if (!p)
        return -1;
    q = p;
    while (q > tr && q[-1] != '\n')
        q--;
    if (sscanf(q, "ST %lld", &step) != 1)
        return -1;
    snprintf(key, sizeof key, "\nEV %lld ", step);
    q = strstr(tr, key);
    if (!q || sscanf(q + strlen(key), "%lld", &t) != 1)
        return -1;
    return (int64_t)t;
}
static void F21_lka_clarified_window_q43(void)
{
    uint64_t seed;
    for (seed = 1; seed <= SC_SEEDS; seed++) {
        sim_setup_t su;
        int64_t ve, lo, ulo;
        CK(load_manifests());
        CK(sim_scenario("F-21-lka", &su));
        CK(sim_run(&SIM, "F-21-lka", &su, MAN, seed, FULL, TR, sizeof TR, &R) == SIM_OK);
        CK(R.state == CORE_ROLLED_BACK && strstr(TR, "reason=protected_evidence_unknown") != NULL);
        CK(R.win.checked == 1u && R.win.t0_us == 0 && R.win.decision_us > 0);
        ve = validate_entry_us(TR);
        CK(ve > 0);
        lo = R.win.t0_us + R.win.reaction_us > ve ? R.win.t0_us + R.win.reaction_us : ve;
        ulo = R.win.t0_us + R.win.max_age_us;
        if (!(R.win.unknown_us >= ulo && R.win.unknown_us <= ulo + SIM_WINDOW_US) ||
            !clar_ok(R.win.t0_us, R.win.reaction_us, ve, R.win.decision_us))
            printf("    F-21 clarified window MISSED: scenario F-21-lka policy full seed %" PRIu64 ": unknown_at=%" PRId64
                   " window=[%" PRId64 ",%" PRId64 "] decision_at=%" PRId64 " validate_entry=%" PRId64
                   " window=[%" PRId64 ",%" PRId64 "] (SPEC §9.2 / SIM_SPEC §9 F-21, Q-43)\n",
                   seed, R.win.unknown_us, ulo, ulo + SIM_WINDOW_US, R.win.decision_us, ve, lo, lo + SIM_WINDOW_US);
        CK(R.win.unknown_us >= ulo && R.win.unknown_us <= ulo + SIM_WINDOW_US);
        CK(clar_ok(R.win.t0_us, R.win.reaction_us, ve, R.win.decision_us));
    }
}
static void F21_neg_clarified_window_rejects_outside(void)
{
    /* VALIDATE entry after t_sub + reaction: the lower bound is the VALIDATE entry */
    CK(clar_ok(0, 50000, 374169, 374169) && clar_ok(0, 50000, 374169, 374169 + SIM_WINDOW_US));
    CK(!clar_ok(0, 50000, 374169, 374168) && !clar_ok(0, 50000, 374169, 374169 + SIM_WINDOW_US + 1));
    /* VALIDATE entry before t_sub + reaction: the lower bound is t_sub + reaction */
    CK(clar_ok(0, 50000, 40000, 50000) && clar_ok(0, 50000, 40000, 55000));
    CK(!clar_ok(0, 50000, 40000, 49999) && !clar_ok(0, 50000, 40000, 55001));
    /* the extractor reads the EV time of the START -> VALIDATE step and refuses a trace without one */
    CK(validate_entry_us("EV 7 1000 X\nST 7 CHECK START\nEV 8 2500 TICK\nST 8 START VALIDATE\n") == 2500);
    CK(validate_entry_us("EV 7 1000 X\nST 7 CHECK START\n") == -1);
}

static const th_case_t cases[] = {
    {"SC_1_clean_rollout", SC_1_clean_rollout},
    {"SC_2_candidate_crash_at_start", SC_2_candidate_crash_at_start},
    {"SC_3_readiness_fails", SC_3_readiness_fails},
    {"SC_4_declared_interference", SC_4_declared_interference},
    {"SC_5_automatic_rollback", SC_5_automatic_rollback},
    {"SC_6_recovery_within_budget_in_tail", SC_6_recovery_within_budget_in_tail},
    {"SC_7_unknown_blocks_promotion", SC_7_unknown_blocks_promotion},
    {"SC_8_clean_without_crash", SC_8_clean_without_crash},
    {"SC_8_crash_cp6_kill", SC_8_crash_cp6_kill},
    {"SC_8_crash_cp7_kill", SC_8_crash_cp7_kill},
    {"SC_9_post_promotion_failure", SC_9_post_promotion_failure},
    {"SC_10_full_rolls_back", SC_10_full_rolls_back},
    {"SC_10_readiness_only_commits", SC_10_readiness_only_commits},
    {"SC_11_tampered_digest_rejected", SC_11_tampered_digest_rejected},
    {"SC_11_wrong_target_rejected", SC_11_wrong_target_rejected},
    {"SC_11_wrong_running_version_rejected", SC_11_wrong_running_version_rejected},
    {"SC_12_cpu3_promoted_with_cost", SC_12_cpu3_promoted_with_cost},
    {"SC_12_cpu1_rolled_back", SC_12_cpu1_rolled_back},
    {"SC_13_mode_changes_in_validate", SC_13_mode_changes_in_validate},
    {"F01_import_fails", F01_import_fails},
    {"F02_stage_fails", F02_stage_fails},
    {"F03_crash_on_start", F03_crash_on_start},
    {"F04_readiness_never", F04_readiness_never},
    {"F05a_lka_heartbeat_stops_validate", F05a_lka_heartbeat_stops_validate},
    {"F05a_lka_heartbeat_stops_watch", F05a_lka_heartbeat_stops_watch},
    {"F05b_mirror_heartbeat_stops_validate", F05b_mirror_heartbeat_stops_validate},
    {"F05b_mirror_heartbeat_stops_watch", F05b_mirror_heartbeat_stops_watch},
    {"F06_frozen_timestamps_lka", F06_frozen_timestamps_lka},
    {"F06_frozen_timestamps_mirror", F06_frozen_timestamps_mirror},
    {"F06b_alive_stops_in_watch", F06b_alive_stops_in_watch},
    {"F06c_offcpu_silent_validate", F06c_offcpu_silent_validate},
    {"F06c_offcpu_silent_watch_note_only", F06c_offcpu_silent_watch_note_only},
    {"F07_warning_crossing", F07_warning_crossing},
    {"F08_deadline_misses", F08_deadline_misses},
    {"F09_route_switch_fails", F09_route_switch_fails},
    {"F10_killed_cp6", F10_killed_cp6},
    {"F10_killed_cp5", F10_killed_cp5},
    {"F10_killed_cp7", F10_killed_cp7},
    {"F11_fails_after_promotion", F11_fails_after_promotion},
    {"F12_killed_cp8", F12_killed_cp8},
    {"F13_ignores_stop", F13_ignores_stop},
    {"F14_route_restore_fails", F14_route_restore_fails},
    {"F17_torn_tail", F17_torn_tail},
    {"F18_qcmctl_hangs", F18_qcmctl_hangs},
    {"F19_check_hold_ends_with_check_passed", F19_check_hold_ends_with_check_passed},
    {"F19_start_mode_not_allowed_holds_then_times_out", F19_start_mode_not_allowed_holds_then_times_out},
    {"F19_validate_mode_not_allowed_holds_then_times_out", F19_validate_mode_not_allowed_holds_then_times_out},
    {"F19b_mode_change_at_switch", F19b_mode_change_at_switch},
    {"F20_guest_reboot_cross_boot", F20_guest_reboot_cross_boot},
    {"F21_never_alive", F21_never_alive},
    {"F21_never_priority", F21_never_priority},
    {"F21_never_lka_window_outside", F21_never_lka_window_outside},
    {"J_write_fails", J_write_fails},
    {"J_sync_stalls", J_sync_stalls},
    {"F21_lka_clarified_window_q43", F21_lka_clarified_window_q43},
    {"F21_neg_clarified_window_rejects_outside", F21_neg_clarified_window_rejects_outside},
};
#define N_EXTRA 2u /* named tests that are not ROWS rows (the F-21 clarified window, Q-43) */

int main(void)
{
    if (sizeof cases / sizeof cases[0] != sizeof ROWS / sizeof ROWS[0] + N_EXTRA) {
        printf("test_sim_scenarios: %zu cases for %zu rows\n", sizeof cases / sizeof cases[0],
               sizeof ROWS / sizeof ROWS[0]);
        return 1;
    }
    return th_run("test_sim_scenarios", cases, sizeof cases / sizeof cases[0]);
}
