/* bv_gw: actuator_gw decision logic (pure C11). Freshness per Amendment 1 A2-A4, state machine per plan
 * §4A.2. docs/VEHICLE_HARNESS.md section 4. */
#ifndef BV_GW_H
#define BV_GW_H
#include <stdint.h>
#include "bv_limits.h"
#include "bv_params.h"
#include "bv_shm.h"

enum { BV_ACTIVE = 0, BV_DEGRADED = 1, BV_UNAVAILABLE = 2 };
const char *bv_state_name(int s);

/* Pure transition table of plan §4A.2. late_* = late verdicts in the last N cycles including the current
 * one; in_state_us = time spent in the current state at this cycle. */
int bv_sm_transition(const bv_params *p, int state, int64_t late_degrade_win, int64_t late_unavail_win, int64_t late_recover_win,
                     int64_t late_unavail_recover_win, int64_t in_state_us);

typedef struct {
    int64_t cycle;
    int fresh, late, warn, gw_late_handling;
    uint32_t cmd_seq; /* of the attached entry, 0 if none */
    int64_t release_us, deadline_us, visible_us, e2e_us, rx_delay_us; /* -1 when no entry was attached */
    int64_t handled_us;
    int state;
    double applied_delta;
} bv_verdict;

typedef struct {
    int valid;
    int64_t cycle;
    bv_cmd cmd;
} bv_pend_slot;

typedef struct {
    const bv_params *p;
    int64_t t0_us, period_us;
    int64_t next_cycle; /* first undecided cycle */
    bv_pend_slot pend[BV_PEND];
    /* verdict memory for decided cycles (race classification) */
    int64_t vcycle[BV_PEND];
    uint8_t vlate[BV_PEND];
    int have_seq;
    uint32_t last_seq;
    /* counters (cumulative) */
    int64_t discarded, dup_ignored, dec_rejected, race_discarded, malformed, fresh_total, late_total;
    /* verdict history: 1 = late */
    uint8_t hist[BV_HIST_MAX];
    int64_t n_decided;
    int state;
    int64_t state_enter_cycle;
    double applied;
    /* ramps: 0 none, 1 ramp-out (UNAVAILABLE), 2 ramp-in (after UNAVAILABLE -> ACTIVE) */
    int ramp_kind;
    int64_t ramp_k, ramp_steps;
    double ramp_from;
} bv_gw;

void bv_gw_init(bv_gw *g, const bv_params *p, int64_t t0_us, int64_t period_us);
/* Classify one drained ring entry: decreasing seq -> dec_rejected; equal seq -> dup_ignored; cycle already
 * decided -> discarded (race_discarded too if it was judged LATE yet visible_us <= its deadline); cycle
 * already holding an entry -> dup_ignored; too far ahead -> malformed; else attached. Returns a code. */
enum { BV_IN_ATTACHED = 0, BV_IN_DUP = 1, BV_IN_DEC = 2, BV_IN_DISCARDED = 3, BV_IN_MALFORMED = 4 };
int bv_gw_ingest(bv_gw *g, const bv_cmd *c);
/* Decide undecided cycles strictly in cycle order at time now_us: FRESH when an entry is attached with
 * visible_us <= D_c (decided at once, even before D_c: the event-driven path), LATE when D_c <= now_us and
 * no such entry. Applies each verdict, then evaluates the state machine once for that cycle. Writes at
 * most max_out verdicts; returns the number written. */
int bv_gw_decide(bv_gw *g, int64_t now_us, bv_verdict *out, int max_out);
int64_t bv_gw_deadline_of(const bv_gw *g, int64_t cycle);
int64_t bv_gw_next_deadline(const bv_gw *g);
/* late verdicts among the last n decided cycles */
int64_t bv_gw_late_in_last(const bv_gw *g, int64_t n);

#endif
