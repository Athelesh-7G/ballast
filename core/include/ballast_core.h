/* core/include/ballast_core.h: the Ballast portable core (docs/SPEC.md, plan §6, §8).
 *
 * step(state, event, now) -> (state', output). Pure C11: no clock, I/O, allocation, system call, global mutable
 * state or floating point (SPEC §1; checked by scripts/check-core-purity.sh). Every time is a signed 64-bit count
 * of microseconds; every name carries its unit. The caller owns every structure (no allocation in the core).
 * Section references "§n" are to docs/SPEC.md unless marked "plan". */
#ifndef BALLAST_CORE_H
#define BALLAST_CORE_H

#include <stddef.h>
#include <stdint.h>

/* ---- limits (SPEC §2, §12.7; all [ASSUMPTION] except OTHER_MAX_AGE_MS, plan §4A.8) ---- */
#define CORE_NOW_MAX_US INT64_C(4611686018427387904) /* 2^62 */
#define CORE_FN_MAX 4u
#define CORE_ACT_CAP_MAX 16u
#define CORE_TRANS_MAX 4u
#define CORE_ACTION_MAX 16u
#define CORE_OTHER_MAX_AGE_MS 1000u
#define CORE_S_MAX 1000000u          /* manifest *_s upper bound */
#define CORE_MS_MAX 1000000000u      /* every *_ms and profile *_us upper bound */
#define CORE_NOTE_CAP_MAX 1000000u   /* ignored_note_cap upper bound */
#define CORE_NONE 0xFFFFFFFFu        /* absent function id / signal */

/* ---- return codes ---- */
enum { CORE_OK = 0, CORE_E_CONFIG = 1, CORE_E_CAPACITY = 2, CORE_E_ARG = 3 };

/* ---- enumerations (§3.1; numeric values are part of the trace format) ---- */
enum core_state_id {
    CORE_IDLE = 0, CORE_CHECK, CORE_IMPORT, CORE_STAGE, CORE_START, CORE_VALIDATE, CORE_PROMOTE, CORE_WATCH,
    CORE_COMMITTED, CORE_REJECTED, CORE_ROLLBACK, CORE_ROLLED_BACK, CORE_ATTENTION, CORE_STATE_COUNT
};
enum core_phase { /* §3.10 */
    CORE_PH_NONE = 0, CORE_PH_INTENT_WAIT, CORE_PH_PRE_HOLD, CORE_PH_EFFECT_WAIT, CORE_PH_DONE_WAIT,
    CORE_PH_CHECK_AWAIT, CORE_PH_CHECK_HOLD
};
enum { CORE_MODE_PARKED = 1, CORE_MODE_DRIVE = 2 };
enum { CORE_RECHECK_START = 1, CORE_RECHECK_PROMOTE = 2 };
enum { CORE_POLICY_FULL = 0, CORE_POLICY_READINESS_ONLY = 1 }; /* D9 (§3.1, §10) */
enum { CORE_BACKEND_NONE = 0, CORE_BACKEND_PREV = 1, CORE_BACKEND_CAND = 2 };
enum { CORE_PASS = 0, CORE_FAIL = 1, CORE_UNKNOWN = 2 };
enum core_signal { CORE_SIG_READY = 0, CORE_SIG_ALIVE = 1, CORE_SIG_PRIORITY = 2, CORE_SIG_ROUTE = 3, CORE_SIG_FN = 4 };
/* D8: the vehicle_mode evidence member (§3.1, §10); a HOLD / DECISION `what`, never a sample signal */
#define CORE_SIG_MODE 5u
#define CORE_NSIG_CAND 4u
/* sample result codes (§4) */
enum { CORE_READY = 1, CORE_NOT_READY = 2, CORE_PROBE_TIMEOUT = 3 };
enum { CORE_RUNNING = 1, CORE_NOT_RUNNING = 2, CORE_SIG_UNAVAILABLE = 3 };
enum { CORE_OBSERVED = 1 };
/* action kinds, in the fixed effect emission order (§7.3) */
enum core_kind {
    CORE_K_IMPORT = 0, CORE_K_STAGE, CORE_K_START, CORE_K_ROUTE_SWITCH, CORE_K_REMOVE_PREVIOUS, CORE_K_CONTAIN,
    CORE_K_ROUTE_RESTORE, CORE_K_STOP_GRACEFUL, CORE_K_STOP_FORCED, CORE_K_COUNT
};
enum core_event_type {
    CORE_EV_START = 1, CORE_EV_CHECK, CORE_EV_CMP, CORE_EV_JD, CORE_EV_JF, CORE_EV_SMP, CORE_EV_MODE, CORE_EV_TICK,
    CORE_EV_CUNAV
};
/* journal record types and names (§5.2) */
enum { CORE_J_INTENT = 0, CORE_J_DONE, CORE_J_DECISION, CORE_J_HOLD, CORE_J_NOTE };
enum {
    CORE_D_UPDATE_REQUEST = 0, CORE_D_CHECK_PASSED, CORE_D_REJECT, CORE_D_PROMOTE, CORE_D_ROLLBACK, CORE_D_COMMIT,
    CORE_D_TERMINAL
};
enum { CORE_H_PRECONDITION = 0, CORE_H_PRECONDITION_CHANGED, CORE_H_UNKNOWN, CORE_H_ROUTE_SWITCH_FAILED };
enum core_note {
    /* informational (§12.4) */
    CORE_N_INVALID_MANIFEST = 0, CORE_N_PRECONDITION_RESTORED, CORE_N_HOLD_CLEARED, CORE_N_OFFCPU_NOT_PASS,
    CORE_N_REMOVE_PREVIOUS_FAILED, CORE_N_CONTAINMENT_NOT_EFFECTIVE, CORE_N_REPORT_BLOCKED,
    CORE_N_CONTAINMENT_UNAVAILABLE, CORE_N_JOURNAL_FAILED,
    /* ignored-event classes (§12.3–§12.5, T-59 … T-63) */
    CORE_N_OUT_OF_ORDER_TIME, CORE_N_NOW_OUT_OF_RANGE, CORE_N_STALE_SAMPLE, CORE_N_FUTURE_TIMESTAMP,
    CORE_N_INVALID_SAMPLE, CORE_N_NOT_SUBSCRIBED, CORE_N_MODE_STALE, CORE_N_UNKNOWN_COMPLETION,
    CORE_N_INVALID_COMPLETION, CORE_N_LATE_COMPLETION, CORE_N_OBSOLETE_COMPLETION, CORE_N_DUPLICATE_COMPLETION,
    CORE_N_CONFLICTING_COMPLETION, CORE_N_DUPLICATE_DURABLE, CORE_N_UNKNOWN_RECORD, CORE_N_CONFLICTING_JOURNAL,
    CORE_N_BUSY, CORE_N_UNEXPECTED_EVENT, CORE_N_DUPLICATE_EVENT,
    /* informational, appended in C-11 (SPEC §12.8 RV-4, Q-39 DR-C1 (a)) */
    CORE_N_RECOVERY, CORE_N_COUNT
};
/* reasons (§11): reject, rollback, UNKNOWN and HOLD reasons share one enumeration */
enum core_reason {
    CORE_R_NONE = 0, CORE_R_TARGET_MISMATCH, CORE_R_RUNNING_VERSION_MISMATCH, CORE_R_DIGEST_MISMATCH,
    CORE_R_PRECONDITION_TIMEOUT, CORE_R_CHECK_TIMEOUT, CORE_R_JOURNAL_FAILED, CORE_R_JOURNAL_TIMEOUT,
    CORE_R_IMPORT_FAILED, CORE_R_STAGE_FAILED, CORE_R_START_FAILED, CORE_R_CANDIDATE_CRASH, CORE_R_ACTION_TIMEOUT,
    CORE_R_ROUTE_SWITCH_FAILED, CORE_R_MODE_CHANGED_AT_SWITCH, CORE_R_MODE_LEFT_ALLOWED, CORE_R_EVIDENCE_FAIL,
    CORE_R_PROTECTED_EVIDENCE_UNKNOWN, CORE_R_OFFCPU_PROTECTED_UNKNOWN, CORE_R_READINESS_TIMEOUT,
    CORE_R_EVIDENCE_UNAVAILABLE, CORE_R_WATCH_EVIDENCE_UNAVAILABLE,
    /* UNKNOWN reasons */
    CORE_R_AWAITING_FIRST_SAMPLE, CORE_R_NEVER_PUBLISHED, CORE_R_MISSING_HEARTBEAT, CORE_R_STALE_SAMPLE,
    CORE_R_PROBE_TIMEOUT, CORE_R_NOT_READY, CORE_R_UNAVAILABLE, CORE_R_INCOMPLETE, CORE_R_ROUTE_IN_TRANSITION,
    /* HOLD reasons */
    CORE_R_MODE_NOT_ALLOWED, CORE_R_ERROR, CORE_R_MISMATCH, CORE_R_TIMEOUT,
    /* D8: rollback (T-69, T-70) and HOLD reason (T-71, T-73) */
    CORE_R_MODE_UNAVAILABLE,
    /* C-11: rollback reason of the recovery entry (SPEC §11, §12.8 RV-4) */
    CORE_R_RECOVERY, CORE_R_COUNT
};
enum { CORE_RES_OK = 0, CORE_RES_FAILED, CORE_RES_TIMEOUT, CORE_RES_UNAVAILABLE };
enum { CORE_CAUSE_NONE = 0, CORE_CAUSE_ERROR, CORE_CAUSE_MISMATCH, CORE_CAUSE_CANDIDATE_CRASH, CORE_CAUSE_TIMEOUT };
/* rollback item statuses (§3.8) */
enum { CORE_CT_NOT_NEEDED = 0, CORE_CT_PENDING, CORE_CT_DONE, CORE_CT_UNAVAILABLE, CORE_CT_FAILED, CORE_CT_TIMEOUT };
enum { CORE_RT_NOT_NEEDED = 0, CORE_RT_PENDING, CORE_RT_RESTORED, CORE_RT_FAILED, CORE_RT_TIMEOUT };
enum {
    CORE_SP_NOT_NEEDED = 0, CORE_SP_PENDING, CORE_SP_GRACEFUL_DONE, CORE_SP_FORCED_PENDING, CORE_SP_DONE,
    CORE_SP_FAILED, CORE_SP_TIMEOUT
};
enum { CORE_REP_REJECTED = 0, CORE_REP_ROLLED_BACK, CORE_REP_ATTENTION, CORE_REP_COMMITTED, CORE_REP_PROMOTION_SUCCESSFUL };
enum { CORE_WHAT_NONE = 0, CORE_WHAT_SIG, CORE_WHAT_KIND };
enum { CORE_LEFT_IMAGE = 1u, CORE_LEFT_CONTAINER = 2u };
enum { CORE_ACT_J = 0, CORE_ACT_EFF, CORE_ACT_REPORT };
enum { CORE_AS_OUTSTANDING = 0, CORE_AS_RESOLVED, CORE_AS_ABANDONED };
enum { CORE_ARES_NONE = 0, CORE_ARES_COMPLETION, CORE_ARES_TIMEOUT };
enum { CORE_SET_P = 0, CORE_SET_C = 1 };

/* ---- configuration (§3.2–§3.4) ---- */
typedef struct {
    uint32_t cpu;
    uint32_t period_us, deadline_us, warn_us;
    uint32_t safety_relevant;
    uint32_t window_ms, budget_samples, max_misses;
    uint32_t has_warn_budget, max_warnings;
    uint32_t max_age_ms, unknown_reaction_ms;
    uint32_t allowed_cpu_mask;
} core_profile_t;

typedef struct {
    uint32_t journal_timeout_ms, check_timeout_ms;
    uint32_t import_timeout_ms, stage_timeout_ms, start_timeout_ms, route_switch_timeout_ms, remove_timeout_ms;
    uint32_t contain_timeout_ms, route_restore_timeout_ms, stop_grace_ms, stop_forced_timeout_ms;
    uint32_t ready_max_age_ms;
    uint32_t ignored_note_cap, act_cap;
    uint32_t mode_max_age_ms; /* D8 (§3.4, §3.6) */
    uint32_t policy_mode;     /* D9: CORE_POLICY_FULL or CORE_POLICY_READINESS_ONLY */
} core_config_t;

typedef struct {
    uint32_t update_id, version_from, version_to, running_version;
    uint32_t allowed_modes, cpu_affinity, priority_cap, recheck, window_ms;
    uint32_t precondition_timeout_s, hold_down_s, rollback_window_s, evidence_timeout_s, watch_evidence_timeout_s;
    uint32_t probe_timeout_ms, readiness_timeout_s;
} core_manifest_t;

/* ---- events (§4); fields not used by the type are ignored ---- */
typedef struct {
    uint32_t type;
    core_manifest_t manifest;                         /* START */
    uint32_t target_ok, version_ok, digest_ok;        /* CHECK (1 = ok) */
    uint32_t txid, aid, kind, out, backend, running;  /* CMP */
    uint32_t mode, mode_seq;                          /* CHECK, CMP, MODE */
    uint32_t rec;                                     /* JD, JF */
    uint32_t sig, fn, a, b, c;                        /* SMP */
    int64_t ts_us;                                    /* CHECK, SMP, MODE */
} core_event_t;

/* ---- output (§5) ---- */
typedef struct {
    uint32_t rec, txid, type, name;
    uint32_t kind, aid, result, cause;   /* INTENT, DONE */
    uint32_t u1, u2, u3;                 /* update_request: update, from, to; check_passed: mode, seq */
    uint32_t reason;                     /* reject, rollback, HOLD */
    uint32_t what_cls, what, fn;         /* rollback, HOLD; fn = CORE_NONE when absent */
    int64_t m1, m2, m3;                  /* rollback measured values (§11) */
    uint32_t contain, route, stop;       /* rollback (initial), terminal (final) */
    uint32_t outcome;                    /* terminal: CORE_ROLLED_BACK or CORE_ATTENTION */
    uint32_t route_short, stop_short;    /* terminal shortfall cause per item; CORE_CAUSE_NONE = none */
    uint32_t left;                       /* terminal: CORE_LEFT_* mask */
    uint64_t ignored, suppressed;        /* reject, commit, terminal */
    int64_t dur_us;                      /* promote hold_us, commit pass_us */
    uint32_t offcpu;                     /* commit */
    uint32_t nfn;                        /* promote: windows of functions 0 … nfn-1 */
    uint32_t win[CORE_FN_MAX][3];        /* promote: late, warnings, samples */
    uint32_t ref;                        /* NOTE */
} core_jrec_t;

typedef struct {
    uint32_t kind, txid, aid;
    int64_t deadline_us;
    uint32_t arg;
} core_eff_t;

typedef struct {
    uint32_t txid, what, rec;
} core_report_t;

typedef struct {
    uint32_t cls; /* CORE_ACT_J / EFF / REPORT */
    core_jrec_t j;
    core_eff_t eff;
    core_report_t rep;
} core_action_t;

typedef struct {
    uint32_t from, to;
} core_trans_t;

typedef struct {
    uint32_t n_trans;
    core_trans_t trans[CORE_TRANS_MAX];
    uint32_t n_act;
    core_action_t act[CORE_ACT_CAP_MAX];
} core_output_t;

/* ---- state (§3.5–§3.10); owned by the caller, changed only by core_init / core_step ---- */
typedef struct {
    uint32_t subscribed, has_fresh, value, unk_obs, unk_reason, stale_seen;
    int64_t t_sub_us, last_fresh_us;
    int64_t m1, m2, m3;
} core_sig_t;

typedef struct {
    uint32_t aid, kind, issued, status, resolution;
    int64_t deadline_us;
    uint32_t out, backend, running, mode, mode_seq; /* the resolving completion */
} core_act_entry_t;

typedef struct {
    core_config_t cfg;
    uint32_t nfn;
    core_profile_t prof[CORE_FN_MAX];
    uint32_t txid;
    core_manifest_t man;
    uint32_t state, phase;
    uint64_t step_count;
    int64_t last_now_us;
    uint32_t next_aid, next_rec, durable_upto, journal_broken, failed_rec;
    uint32_t check_passed, check_passed_rec;
    int64_t t_check_us;
    uint32_t awaiting, awaited_rec;
    int64_t awaited_deadline_us;
    uint32_t fwd_kind, fwd_aid, fwd_intent_rec;
    uint32_t hold_set;
    int64_t hold_since_us, promote_hold_since_us;
    uint32_t pre_hold;
    int64_t pre_hold_since_us;
    uint32_t last_hold_set, last_hold_sig, last_hold_fn, last_hold_reason;
    int64_t t_watch_us;
    uint32_t cpass_set;
    int64_t cpass_since_us;
    uint32_t offcpu_noted_mask, offcpu_mask;
    uint32_t seq_pre, switch_done;
    uint32_t containment_unavailable;
    uint32_t mode_known, mode, mode_seq;
    int64_t mode_ts_us;
    core_sig_t sig[CORE_NSIG_CAND];
    core_sig_t fn[CORE_FN_MAX];
    uint32_t import_attempted, stage_attempted, start_attempted, route_switch_attempted;
    uint32_t rb_reason;
    uint32_t rb_contain, rb_route, rb_stop, rb_contain_cause, rb_route_cause, rb_stop_cause;
    uint32_t rb_contain_aid, rb_route_aid, rb_graceful_aid, rb_forced_aid;
    uint32_t n_actions;
    core_act_entry_t actions[CORE_ACTION_MAX];
    uint32_t remove_aid, remove_intent_rec;
    uint32_t term_rec, term_what, report_done, report_blocked_noted;
    int64_t term_emit_us;
    uint64_t ignored_events, ignored_notes, ignored_suppressed;
} core_state_t;

/* ---- recovery input (SPEC §12.8 RV-1; filled by the caller from docs/JOURNAL_FORMAT.md J-28) ---- */
/* C-16: one rollback-kind DONE record as the recovery input reports it (SPEC §12.8 RV-1) */
typedef struct {
    uint32_t present; /* 0 = no DONE of this kind after the last DECISION rollback */
    uint32_t result;  /* CORE_RES_OK, CORE_RES_FAILED or CORE_RES_TIMEOUT */
    uint32_t cause;   /* CORE_CAUSE_NONE, _ERROR, _MISMATCH or _TIMEOUT */
} core_rb_done_t;

typedef struct {
    uint32_t has_tx;       /* 0 = the journal prefix holds no transaction */
    uint32_t txid;
    uint32_t last_rec;     /* the transaction's highest record id */
    uint32_t max_aid;      /* highest aid in an INTENT or DONE (0 = none) */
    uint32_t intent_mask;  /* bit k: a forward INTENT of kind k (CORE_K_IMPORT … CORE_K_REMOVE_PREVIOUS) */
    uint32_t has_terminal; /* a DECISION reject, commit or terminal record */
    uint32_t has_recovery; /* the transaction's last DECISION rollback has reason recovery */
    /* C-16 (SPEC §12.8 RV-1, RV-10; Q-57 (b)): the last DONE of each rollback kind after the last DECISION rollback */
    core_rb_done_t route_restore, stop_graceful, stop_forced;
} core_recovery_in_t;

/* ---- core API ---- */
/* Validation (§3.2–§3.4): return 1 if valid, 0 if not. core_manifest_valid uses the state's profiles and config. */
int core_config_valid(const core_config_t *cfg);
int core_profiles_valid(uint32_t nfn, const core_profile_t *prof);
int core_manifest_valid(const core_state_t *st, const core_manifest_t *m);

/* INIT pseudo-event (§4): IDLE state for transaction txid; protected functions subscribed at now.
 * CORE_E_CONFIG for an invalid config or profile set or now outside 0 … CORE_NOW_MAX_US; CORE_E_ARG on NULL. */
int core_init(core_state_t *st, uint32_t txid, uint32_t nfn, const core_profile_t *prof, const core_config_t *cfg,
              int64_t now_us);

/* One atomic step (§7.1). CORE_OK: *st and *out hold the new state and the output. CORE_E_CAPACITY (T-66):
 * *st unchanged, *out empty. CORE_E_ARG on NULL. */
int core_step(core_state_t *st, const core_event_t *ev, int64_t now_us, core_output_t *out);

/* Recovery entry (SPEC §12.8 RV-1 … RV-9; Q-39 DR-C1 (a)): the first step after core_init at supervisor recovery.
 * Pure, as core_step. CORE_OK: *st and *out hold the new state and the output (empty when RV-2 applies).
 * CORE_E_ARG on NULL or an input or state outside RV-8: nothing written. CORE_E_CAPACITY (T-66): *st unchanged,
 * *out empty. */
int core_recover(core_state_t *st, const core_recovery_in_t *in, int64_t now_us, core_output_t *out);

/* Evidence queries (§9, §10): status of a signal (fn = function id for CORE_SIG_FN) or of the set P / C at now.
 * reason (may be NULL) receives the UNKNOWN reason or CORE_R_NONE. An unsubscribed signal is UNKNOWN. */
uint32_t core_signal_status(const core_state_t *st, uint32_t sig, uint32_t fn, int64_t now_us, uint32_t *reason);
int64_t core_signal_elapsed(const core_state_t *st, uint32_t sig, uint32_t fn, int64_t now_us);
uint32_t core_set_status(const core_state_t *st, uint32_t set, int64_t now_us);

/* Rollback terminal decision as a pure function (§8.3, Appendix A). Statuses use the CORE_CT_/RT_/SP_ values
 * (stop: CORE_SP_GRACEFUL_DONE and CORE_SP_DONE both mean "done"); causes are CORE_CAUSE_ERROR / MISMATCH for a
 * failed item. */
typedef struct {
    uint32_t outcome;     /* CORE_ROLLED_BACK or CORE_ATTENTION */
    uint32_t route_short; /* CORE_CAUSE_NONE or the cause (CORE_CAUSE_TIMEOUT for a timeout) */
    uint32_t stop_short;
} core_rb_outcome_t;
core_rb_outcome_t core_rollback_outcome(uint32_t contain, uint32_t route, uint32_t route_cause, uint32_t stop,
                                        uint32_t stop_cause);

/* Canonical delivery order for events of the same now (§7.5): <0, 0, >0. */
int core_event_canon_cmp(const core_event_t *a, const core_event_t *b);

/* ---- canonical decision trace (§14) into a caller buffer; no allocation, no stdio ---- */
typedef struct {
    char *buf;
    size_t cap, len;
    uint32_t overflow; /* 1 once a line did not fit (the line is dropped; buf stays NUL-terminated) */
} core_trace_t;
void core_trace_begin(core_trace_t *t, char *buf, size_t cap);
void core_trace_init_line(core_trace_t *t, int64_t now_us, uint32_t txid, uint32_t nfn);
/* the INIT line with the policy token of T-80 (" policy=readiness_only" only under readiness_only) */
void core_trace_init_line_p(core_trace_t *t, int64_t now_us, uint32_t txid, uint32_t nfn, uint32_t policy_mode);
void core_trace_step(core_trace_t *t, uint64_t step_no, int64_t now_us, const core_event_t *ev,
                     const core_output_t *out);
/* the recovery step (§14.1 RECOVER line, then the ST and AC lines as core_trace_step); nothing if t or in is NULL */
void core_trace_recover(core_trace_t *t, uint64_t step_no, int64_t now_us, const core_recovery_in_t *in,
                        const core_output_t *out);
/* "-" or "route_not_restored:<cause>,candidate_not_stopped:<cause>" (§8.3); returns the length written. */
size_t core_shortfall_text(uint32_t route_short, uint32_t stop_short, char *buf, size_t cap);

/* ---- invariants (§13, docs/INVARIANTS.md) ---- */
enum { CORE_INV_PASS = 0, CORE_INV_FAIL = 1, CORE_INV_NOT_EVALUABLE = 2, CORE_INV_PASS_WITH_UNKNOWN = 3 };
enum core_inv_reason {
    CORE_IR_OK = 0, CORE_IR_NO_WORLD, CORE_IR_NO_STEP, CORE_IR_SPECIFIED_LATER, CORE_IR_EXTERNAL, CORE_IR_BAD_ID,
    CORE_IR_TWO_AUTHORITATIVE, CORE_IR_NONE_AUTHORITATIVE, CORE_IR_DRAIN_EXCEEDED, CORE_IR_PROMOTE_NOT_ALL_PASS,
    CORE_IR_PROMOTE_HOLD_SHORT, CORE_IR_UNKNOWN_TO_PASS_WITHOUT_SAMPLE, CORE_IR_REMOVE_BEFORE_COMMIT_DURABLE,
    CORE_IR_SWITCH_OK_WITHOUT_CONFIRMATION, CORE_IR_PROMOTION_REPORTED_UNDURABLE, CORE_IR_REPORT_UNDURABLE,
    CORE_IR_FAILED_TRANSITION_ADVANCED, CORE_IR_ROLLED_BACK_WORLD_MISMATCH, CORE_IR_ATTENTION_SHORTFALL_MISMATCH,
    CORE_IR_EFFECT_WITHOUT_CHECK, CORE_IR_POLICY_READINESS_ONLY, CORE_IR_UNCONFIRMED_ITEM,
    /* C-11, BI-7 (SPEC §13) */
    CORE_IR_NO_RECOVERY, CORE_IR_RECOVERY_MISMATCH, CORE_IR_RECOVERY_NOT_IDEMPOTENT
};
typedef struct {
    uint32_t present;              /* 0 = no observed world (BI-1, BI-11 NOT_EVALUABLE) */
    uint32_t proxy_closed;
    uint32_t authoritative_prev, authoritative_cand;
    uint32_t old_backend_open_connections;
    int64_t drain_elapsed_us, drain_limit_us;
    uint32_t candidate_running;
} core_world_t;
typedef struct { /* §3.11; any member may be NULL (then the invariants that need it are NOT_EVALUABLE) */
    const core_state_t *before, *after;
    const core_event_t *event;
    int64_t now_us;
    const core_output_t *output;
    const core_world_t *world;
    const core_recovery_in_t *recovery; /* C-11: set only for the core_recover step (BI-7) */
} core_snapshot_t;
typedef struct {
    uint32_t result[14], reason[14]; /* index 1 … 13 */
    uint32_t pass, fail, not_evaluable;
    uint32_t complete; /* not_evaluable == 0 */
    uint32_t verified; /* fail == 0 && complete && pass_with_unknown == 0 */
    uint32_t pass_with_unknown; /* Q-44: counted apart, never as pass */
} core_inv_summary_t;
uint32_t core_invariant(uint32_t bi, const core_snapshot_t *s, uint32_t *reason);
void core_invariants_all(const core_snapshot_t *s, core_inv_summary_t *sum);
/* CORE-EXECUTABLE, EXTERNAL or SPECIFIED-LATER as text (§13), or "?" */
const char *core_invariant_class(uint32_t bi);

const char *core_state_name(uint32_t state);

#endif
