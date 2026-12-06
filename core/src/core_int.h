/* core/src/core_int.h: internal interface of the Ballast core (not part of the public API). Pure C11. */
#ifndef BALLAST_CORE_INT_H
#define BALLAST_CORE_INT_H

#include "ballast_core.h"

#define CX_NO_NOTE CORE_N_COUNT       /* "no ignored-event class" */
#define CX_IN_TRANSITION 0xFFFFFFFEu  /* route expected backend during the switch (SPEC §9.3) */

/* One step in progress (SPEC §7.1): the working copy of the state and the output being assembled. */
typedef struct {
    core_state_t *s;
    int64_t now;
    core_action_t j[CORE_ACT_CAP_MAX];   /* journal records in production order */
    uint32_t nj;
    core_action_t eff[CORE_ACT_CAP_MAX]; /* effect requests (sorted by kind at assembly) */
    uint32_t neff;
    core_action_t rep[CORE_ACT_CAP_MAX]; /* reports */
    uint32_t nrep;
    uint32_t ign, ign_name, ign_ref;     /* the ignored-event NOTE of this step (§12.4) */
    core_trans_t trans[CORE_TRANS_MAX];
    uint32_t ntrans;
    uint32_t overflow;                   /* T-66: a limit would be exceeded */
    uint32_t ended;                      /* a row moved the state to ROLLBACK, REJECTED or a terminal state */
    core_action_t scratch;               /* target of writes after an overflow */
} cx_t;

/* units (SPEC §2) */
int64_t cx_ms(uint32_t ms);
int64_t cx_s(uint32_t s);

/* states */
int cx_terminal(uint32_t state);
int cx_forward(uint32_t state); /* IMPORT, STAGE, START, PROMOTE */

/* output and the outstanding-action table (actions.c) */
core_jrec_t *cx_j(cx_t *c, uint32_t type, uint32_t name);
void cx_note(cx_t *c, uint32_t name, uint32_t ref);     /* informational NOTE (not capped) */
void cx_ignore(cx_t *c, uint32_t name, uint32_t ref);   /* ignored-event NOTE (capped, §12.4) */
void cx_ignore_silent(cx_t *c);                         /* counted, no NOTE (§9.3) */
void cx_eff(cx_t *c, uint32_t kind, uint32_t aid, int64_t deadline_us, uint32_t arg);
void cx_report(cx_t *c, uint32_t what, uint32_t rec);
void cx_trans(cx_t *c, uint32_t to);
core_act_entry_t *cx_act_new(cx_t *c, uint32_t kind);   /* allocates the next aid */
core_act_entry_t *cx_act_find(core_state_t *s, uint32_t aid);
const core_act_entry_t *cx_act_find_c(const core_state_t *s, uint32_t aid);
int64_t cx_timeout_us(const core_state_t *s, uint32_t kind);
core_act_entry_t *cx_issue(cx_t *c, uint32_t kind, uint32_t arg); /* new aid + EFF (rollback actions) */

/* evidence (evidence.c) */
core_sig_t *cx_sig(core_state_t *s, uint32_t sig, uint32_t fn);
const core_sig_t *cx_sig_c(const core_state_t *s, uint32_t sig, uint32_t fn);
int64_t cx_max_age_us(const core_state_t *s, uint32_t sig, uint32_t fn);
void cx_subscribe(core_state_t *s, uint32_t sig, int64_t now);
int cx_colocated(const core_state_t *s, uint32_t fn);
uint32_t cx_route_expected(const core_state_t *s);
void cx_on_sample(cx_t *c, const core_event_t *e);
uint32_t cx_mode_class(const core_state_t *s, uint32_t mode, uint32_t seq, int64_t ts, int64_t now);
void cx_mode_set(core_state_t *s, uint32_t mode, uint32_t seq, int64_t ts);
int cx_mode_allowed(const core_state_t *s);
int cx_mode_value_allowed(const core_state_t *s, uint32_t mode);
/* D8 (SPEC §3.6, §10) */
int cx_restricted(const core_state_t *s);                    /* allowed_modes != 6 */
int cx_mode_stale(const core_state_t *s, int64_t now);       /* restricted, known, age >= mode_max_age */
int cx_mode_usable(const core_state_t *s, int64_t now);      /* U(now) */
int cx_mode_member_unknown(const core_state_t *s, int64_t now); /* the vehicle_mode member of P/C is UNKNOWN */
uint32_t cx_mode_hold_reason(const core_state_t *s);         /* mode_not_allowed or mode_unavailable */
/* D9 (SPEC §10): 0 if the policy does not consult this signal (readiness_only: candidate_priority, functions) */
int cx_consulted(const core_state_t *s, uint32_t sig);

/* rollback (rollback.c) */
void cx_rb_enter(cx_t *c, uint32_t reason, uint32_t what_cls, uint32_t what, uint32_t fn, int64_t m1, int64_t m2,
                 int64_t m3);
void cx_rb_complete(cx_t *c, core_act_entry_t *a, const core_event_t *e);
void cx_rb_timeout(cx_t *c, core_act_entry_t *a);
void cx_rb_terminal_check(cx_t *c);
uint32_t cx_left(const core_state_t *s);

/* recovery (recover.c, SPEC §12.8): 1 if RV-2 applies (no action) */
int cx_recovery_no_action(const core_recovery_in_t *in);

#endif
