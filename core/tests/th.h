/* core/tests/th.h: test harness for the Ballast core tests (B1 Task 3.2). Tests are written from docs/SPEC.md;
 * the configuration and schedules are those of SPEC §14.2 (Example 1) unless a test says otherwise.
 * Every test is a function registered with its id; the id is what docs/TRACE.md lists. */
#ifndef BALLAST_TH_H
#define BALLAST_TH_H
#include <stdio.h>
#include <string.h>
#include "ballast_core.h"

typedef struct {
    core_state_t st;
    core_output_t out;
    int rc;
    int64_t now;
    core_trace_t trace;
    char full[1 << 18];
    char last[16384]; /* ST/AC lines of the last step, step number replaced by '*' */
} th_t;

extern th_t *T;        /* the harness of the running test (static storage) */
extern int th_test_failed;

/* registry */
typedef void (*th_fn)(void);
typedef struct { const char *id; th_fn fn; } th_case_t;
int th_run(const char *suite, const th_case_t *cases, size_t n);

/* checks: record a failure with file:line and a message; never abort */
void th_ck(int ok, const char *file, int line, const char *what);
#define CK(c) th_ck((c) ? 1 : 0, __FILE__, __LINE__, #c)
void th_ck_str(const char *got, const char *want, const char *file, int line);
#define CK_STR(got, want) th_ck_str((got), (want), __FILE__, __LINE__)
#define CK_LAST(want) th_ck_str(T->last, (want), __FILE__, __LINE__)

/* configuration of SPEC §14.2 */
core_config_t th_cfg(void);
core_manifest_t th_m1(void);              /* M1: cpu 3 */
core_manifest_t th_m2(void);              /* M2: cpu 1 */
core_profile_t th_mirror(void);           /* E-MIRROR function */
core_profile_t th_lka(void);              /* E-LKA function */

/* a fresh harness: core_init(txid 7, now 0) with the given profiles and config; returns the init rc */
int th_init_cfg(const core_profile_t *prof, uint32_t nfn, const core_config_t *cfg);
int th_init(const core_profile_t *prof, uint32_t nfn);
int th_init_mirror(void);                 /* E-MIRROR */
int th_init_lka(void);                    /* E-LKA */
int th_init_both(void);                   /* fn0 = mirror timing on cpu 1 (off-CPU for M1), fn1 = mirror (cpu 3) */

/* events */
core_event_t e_start(const core_manifest_t *m);
core_event_t e_check(uint32_t t, uint32_t v, uint32_t d, uint32_t mode, uint32_t seq, int64_t ts);
core_event_t e_cmp(uint32_t aid, uint32_t kind, uint32_t out, uint32_t backend, uint32_t running, uint32_t mode,
                   uint32_t seq);
core_event_t e_cmptx(uint32_t txid, uint32_t aid, uint32_t kind, uint32_t out, uint32_t backend, uint32_t running);
core_event_t e_jd(uint32_t rec);
core_event_t e_jf(uint32_t rec);
core_event_t e_smp(uint32_t sig, uint32_t fn, int64_t ts, uint32_t a, uint32_t b, uint32_t c);
core_event_t e_mode(uint32_t mode, uint32_t seq, int64_t ts);
core_event_t e_tick(void);
core_event_t e_cunav(void);

/* deliver one event at now; returns the step rc and fills T->out, T->last, T->full */
int S(int64_t now, core_event_t ev);
/* optional hook called after every successful step with the state before it (invariant tests) */
typedef void (*th_hook_fn)(const core_state_t *before, const core_event_t *ev, int64_t now);
extern th_hook_fn th_hook;

/* output queries on T->out */
int th_count(uint32_t cls);
const core_action_t *th_j(uint32_t type, uint32_t name);   /* first J record of type/name, or NULL */
const core_action_t *th_eff(uint32_t kind);                /* first EFF of kind, or NULL */
const core_action_t *th_rep(uint32_t what);                /* first REPORT, or NULL */
int th_note(uint32_t name);                                /* 1 if a NOTE of that name was emitted */

/* scenario helpers (Example 1 schedule, SPEC §14.3); each CKs its own progress */
void th_to_check(const core_manifest_t *m);       /* step 1: START at 1000 -> CHECK */
void th_to_import(const core_manifest_t *m);      /* + step 2: CHECK ok at 2000 -> IMPORT (INTENT rec 3, aid 1) */
void th_to_validate(const core_manifest_t *m);    /* steps 1-11 -> VALIDATE at 11000 (next rec 9, next aid 4) */
/* candidate signals and every function PASS at now (route expects PREV before the switch, CAND after) */
void th_all_pass(int64_t now);
/* function windows every 100 ms in [t0, t1], candidate signals every 500 ms from t0; no TICK */
void th_feed(int64_t t0, int64_t t1);
void th_to_promote(const core_manifest_t *m);     /* -> PROMOTE INTENT_WAIT at 1020000 (INTENT rec 10, aid 4) */
void th_to_switch(const core_manifest_t *m);      /* + JD 10 at 1021000 -> PROMOTE EFFECT_WAIT (switch aid 4) */
void th_to_watch(const core_manifest_t *m);       /* + CMP ok 1022000, JD 11 at 1023000 -> WATCH (next rec 12) */

core_manifest_t th_m_drive_only(void);      /* M1 with allowed_modes = DRIVE only (mask 4) */
void th_to_import_effect(const core_manifest_t *m); /* IMPORT EFFECT_WAIT: EFF import at 3000 (deadline 5003000) */
void th_to_import_done(const core_manifest_t *m);   /* IMPORT DONE_WAIT (DONE rec 4) */
void th_to_stage_done(const core_manifest_t *m);    /* STAGE DONE_WAIT (DONE rec 6) */
void th_to_start_intent(const core_manifest_t *m);  /* START INTENT_WAIT (INTENT rec 7, aid 3) at 8000 */
void th_to_start_effect(const core_manifest_t *m);  /* START EFFECT_WAIT: EFF start at 9000 (deadline 5009000) */
void th_to_start_prehold(void);  /* drive-only; mode PARKED (seq 6) at 8500; JD 7 at 9000 -> START PRE_HOLD (HOLD rec 8) */
void th_validate_rollback(void); /* VALIDATE -> ROLLBACK at 30000 (alive FAIL): contain aid 4 dl 80000, graceful aid 5 dl 230000, next rec 10 */
void th_watch_rollback(void);    /* Example 3: WATCH -> ROLLBACK at 1150000: aids 5/6/7, dl 1200000/1250000/1350000, next rec 13 */
void th_check_hold(core_manifest_t *m); /* drive-only; CHECK hold at 2000 (HOLD rec 2) */

#endif
