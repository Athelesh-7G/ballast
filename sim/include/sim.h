/* sim/include/sim.h: the seeded deterministic simulator (docs/SIM_SPEC.md, rules S-1 … S-40).
 *
 * The simulator is the driver around the pure core: it owns the clock, models the world (container runtime, proxy,
 * evidence and mode generators, journal), builds events in the canonical order, calls core_step, applies the actions
 * to its models and feeds the results back as events. It uses the real journal codec and reader (parse/, J-n) and
 * the real manifest parser (parse/, M-n). Pure C11 like the core: no clock, I/O, allocation or static mutable state;
 * the caller owns every buffer (sim_t is large: allocate it statically). Every time it reports is the simulated
 * clock, not a QNX measurement. */
#ifndef BALLAST_SIM_H
#define BALLAST_SIM_H

#include <stddef.h>
#include <stdint.h>

#include "ballast_core.h"
#include "ballast_journal.h"
#include "ballast_manifest.h"
#include "sim_prng.h"

#define SIM_Q_MAX 512u                      /* S-5 [ASSUMPTION] */
#define SIM_J_MAX 65536u                    /* S-17 [ASSUMPTION] */
#define SIM_JREC_MAX (SIM_J_MAX / J_REC_MIN) /* most entries the journal buffer can hold */
#define SIM_FAULT_MAX 4u
#define SIM_EFF_MAX 32u
#define SIM_TICK_US 5000                    /* S-6 */
#define SIM_WINDOW_US 5000                  /* plan §9.2 window width (+5 ms); fixed, independent of the tick (S-34) */
#define SIM_SWEEP_DELAY_US 20000 /* S-37: maximum delivery delay of a candidate sample in sweep mode [ASSUMPTION] */
#define SIM_TXID 7u                         /* S-30 */
#define SIM_ALLOWED_CPU_MASK 0xAu           /* CPUs {1, 3}: config/functions.json */
#define SIM_IR_N 32u                        /* room for every enum core_inv_reason value */

/* ---- return codes of sim_run (a run that ends normally is SIM_OK, whatever the core decided) ---- */
enum {
    SIM_OK = 0,
    SIM_E_ARG,       /* NULL argument or an invalid setup */
    SIM_E_CONFIG,    /* core_init refused the configuration */
    SIM_E_QUEUE,     /* S-5: the event queue overflowed */
    SIM_E_JOURNAL,   /* S-17: the journal buffer overflowed or the writer refused a record */
    SIM_E_JCHECK,    /* S-19: the journal read back differs from the run's J actions */
    SIM_E_CORE,      /* core_step returned an error */
    SIM_E_TRACE,     /* the trace buffer overflowed */
    SIM_E_LIMIT,     /* S-30: the time or step limit was reached (an error unless the setup expects it) */
    SIM_E_COUNT
};

/* ---- profile sets and manifests (S-29) ---- */
enum { SIM_PS_LKA = 0, SIM_PS_MIRROR, SIM_PS_BOTH, SIM_PS_COUNT };
enum {
    SIM_MF_150 = 0, SIM_MF_RC2_COMFORT, SIM_MF_RC2_STEERING, SIM_MF_RC3_COMFORT, SIM_MF_RC3_STEERING, SIM_MF_RC4,
    SIM_MF_RC5, SIM_MF_TAMPERED, SIM_MF_200_PARKED, SIM_MF_COUNT
};
/* the file name (in sim/manifests/) of each SIM_MF_* entry */
extern const char *const sim_manifest_file[SIM_MF_COUNT];
/* M-22 id table: version and update-id strings -> numeric ids [ASSUMPTION values] */
extern const mf_id_t sim_ids[];
extern const size_t sim_n_ids;
/* parse one manifest file's bytes with the real parser (M-1 … M-23) and convert it (M-22); returns an mf_err */
int sim_load_manifest(const uint8_t *buf, size_t len, core_manifest_t *out);

/* ---- candidate models (S-26) ---- */
enum { SIM_M_GOOD = 0, SIM_M_CRASH, SIM_M_NOREADY, SIM_M_RC2, SIM_M_RC3, SIM_M_POSTFAIL, SIM_M_HOT, SIM_M_COUNT };

/* ---- faults (S-27) ---- */
enum {
    SIM_F_IMPORT_FAIL = 1, SIM_F_STAGE_FAIL, SIM_F_HANG, SIM_F_IGNORE_STOP, SIM_F_SWITCH_FAIL, SIM_F_RESTORE_FAIL,
    SIM_F_HB_STOP, SIM_F_HB_FREEZE, SIM_F_NEVER, SIM_F_ALIVE_STOP, SIM_F_MODE, SIM_F_MODE_AT_SWITCH, SIM_F_JFAIL,
    SIM_F_JSTALL, SIM_F_COUNT
};
#define SIM_AT_ABS 0xFFFFFFFFu /* sim_fault_t.anchor: at_us is an absolute time */
typedef struct {
    uint32_t kind;
    uint32_t arg;    /* HANG: effect kind; HB_*: function id; NEVER: CORE_SIG_* (CORE_SIG_FN + i for function i);
                      * MODE: CORE_MODE_*; JFAIL / JSTALL: the core rec */
    uint32_t anchor; /* SIM_AT_ABS, or a core state: the time counts from the first step that enters it */
    int64_t at_us;   /* absolute time or offset from the anchor (time faults only) */
} sim_fault_t;

/* ---- crash points (S-20, S-31) ---- */
enum { SIM_CP_NONE = 0, SIM_CP_5, SIM_CP_6, SIM_CP_7, SIM_CP_8, SIM_CP_STEP };
typedef struct {
    uint32_t point; /* SIM_CP_* */
    uint32_t power; /* 0 = kill, 1 = power loss */
    uint64_t step;  /* SIM_CP_STEP: crash before delivering this step */
} sim_crash_t;

/* ---- S-39 adversarial classes (bits of sim_setup_t.adv; drawn from the adversarial stream only) ---- */
enum {
    SIM_ADV_DUP = 1u,       /* a completion is delivered a second time, 0 … 50 ms later */
    SIM_ADV_LATE = 2u,      /* a completion is delivered late, 1 µs … 2 s after the operation took effect */
    SIM_ADV_STALE = 4u,     /* the previous sample of a signal is re-delivered just after a newer one */
    SIM_ADV_DELAY = 8u,     /* samples are delivered uniform(0, SIM_ADV_DELAY_US) late: out of timestamp order */
    SIM_ADV_MODE = 16u,     /* the vehicle mode flips at random MODE periods */
    SIM_ADV_UNKNOWN = 32u,  /* events of an unknown type and samples of an unknown signal */
    SIM_ADV_NULL = 64u,     /* before a step, core_step is called with each argument NULL in turn */
    SIM_ADV_JD = 128u,      /* a journal-durable event is delivered a second time */
    SIM_ADV_ALL = 255u
};
#define SIM_ADV_NCLASS 8u
#define SIM_ADV_DELAY_US 10000 /* S-39 [ASSUMPTION] */

struct sim_s;
/* S-40: called after every successful core step (after the trace line and the invariants, before the effects reach
 * the world); s->before, s->st, s->out and s->now describe that step. May be NULL. */
typedef void (*sim_observe_fn)(void *ctx, const struct sim_s *s, const core_event_t *ev);

/* ---- one run's setup ---- */
typedef struct {
    uint32_t pset, mf, model;
    uint32_t target_ok, version_ok, digest_ok; /* the CHECK result (S-30) */
    uint32_t mode0;                            /* the vehicle mode at t = 0 */
    uint32_t nfault;
    sim_fault_t fault[SIM_FAULT_MAX];
    sim_crash_t crash;
    int64_t limit_us;      /* time limit (0: SIM_LIMIT_US) */
    uint64_t max_steps;    /* step limit (0: none) */
    uint32_t expect_limit; /* 1: reaching a limit is the expected end, not an error */
    uint32_t window;       /* 1: check the S-34 reaction window of fault[0] (hb_stop, hb_freeze or never) */
    int64_t tick_us;       /* TICK period; 0 = SIM_TICK_US (S-6). Other values only for the S-38 window analysis */
    uint32_t sweep;        /* 1: S-37 sweep mode (start duration over [0, start timeout), candidate signals also
                            * published in START, delivery delayed uniform(0, SIM_SWEEP_DELAY_US)) */
    uint32_t adv;          /* S-39: SIM_ADV_* bits; 0 = none (property tests only) */
    sim_observe_fn observe; /* S-40 (property tests only) */
    void *observe_ctx;
} sim_setup_t;
#define SIM_LIMIT_US INT64_C(100000000) /* 100 s of simulated time */

/* the named scenarios (S-29 … S-31; tables §8, §9 of docs/SIM_SPEC.md): fills *su, returns 1, or 0 if unknown */
int sim_scenario(const char *id, sim_setup_t *su);
const char *sim_scenario_id(uint32_t i); /* the i-th scenario id, NULL past the last */
/* S-31: "CP-5" / "CP-6" / "CP-7" / "CP-8" / "step:<n>" and "kill" / "power"; returns 1, or 0 if not recognised */
int sim_crash_parse(const char *point, const char *kind, sim_crash_t *out);
/* S-32: the campaign generator (component 5 of the seed's streams) */
void sim_campaign_setup(uint64_t seed, uint64_t max_steps, sim_setup_t *su);

/* ---- event queue (S-5) ---- */
typedef struct {
    int64_t t;
    uint32_t seq;        /* insertion order */
    uint32_t internal;   /* 0: a core event; 1: an internal world item */
    uint32_t ik, ia;     /* internal kind and argument */
    core_event_t ev;
} sim_item_t;
typedef struct {
    uint32_t n, next_seq;
    sim_item_t it[SIM_Q_MAX];
} sim_queue_t;
void sim_q_init(sim_queue_t *q);
int sim_q_push(sim_queue_t *q, const sim_item_t *it); /* SIM_OK or SIM_E_QUEUE (the item is not added) */
/* remove the next item: the minimum by time; at equal time internal items first in insertion order, then core
 * events by core_event_canon_cmp, then insertion order. Returns 0 if the queue is empty. */
int sim_q_pop(sim_queue_t *q, sim_item_t *out);

/* ---- proxy (S-9) ---- */
enum { SIM_BE_PREV = CORE_BACKEND_PREV, SIM_BE_CAND = CORE_BACKEND_CAND, SIM_BE_CLOSED = 3 };
typedef struct {
    uint32_t backend, last_aid;
} sim_proxy_t;
/* apply a route operation (backend PREV or CAND) with action id aid: applied (returns 1) only if aid > last_aid */
int sim_proxy_apply(sim_proxy_t *p, uint32_t aid, uint32_t backend);

/* ---- results ---- */
typedef struct {
    uint32_t checked;               /* a reaction window was checked (S-34) */
    uint32_t ok;                    /* both instants inside their windows */
    int64_t t0_us, unknown_us, decision_us;
    int64_t max_age_us, reaction_us;
} sim_window_t;
typedef struct {
    uint32_t err;                   /* SIM_OK or SIM_E_* */
    uint64_t steps;
    int64_t now_us;
    uint32_t state, reported;       /* the core state at the end (or at the crash) */
    uint32_t inv[14][4];            /* per BI-k: pass, fail, not evaluable, pass with unknown (Q-44) */
    uint32_t inv_reason[14][SIM_IR_N];
    uint32_t inv_pass, inv_fail, inv_ne, inv_pwu;
    sim_window_t win;
    uint32_t jstatus;               /* the reader's status at the end (S-19) */
    uint32_t jrecords;              /* trusted entries read back */
    uint32_t crashed;               /* a crash point was reached */
    uint32_t q39_act, q39_restore, q39_stop;
    uint32_t end_backend, end_running; /* the world at the end */
    uint32_t tail_windows, tail_over_budget; /* protected-function windows in the 1 s tail, and those over budget */
    uint64_t digest;                /* FNV-1a 64 of the trace */
    uint32_t adv_n[SIM_ADV_NCLASS]; /* S-39: injections per class (bit order) */
    uint32_t null_calls, null_bad;  /* S-39 NULL calls, and those not returning E_ARG with the state unchanged */
} sim_result_t;

/* ---- the simulator ---- */
typedef struct {
    uint32_t kind, aid, txid, used;
} sim_eff_t;
typedef struct sim_s {
    /* inputs */
    sim_setup_t su;
    core_manifest_t man;
    uint64_t seed;
    uint32_t policy;
    sim_rng_t rng[SIM_NCOMP];
    sim_rng_t adv_rng; /* S-39: the stream after the S-3 components (S-3 itself unchanged) */
    core_event_t adv_prev[CORE_NSIG_CAND + CORE_FN_MAX]; /* S-39 STALE: the last sample per signal */
    int64_t adv_prev_at[CORE_NSIG_CAND + CORE_FN_MAX];   /* its delivery time (-1: none) */
    /* core */
    core_config_t cfg;
    uint32_t nfn;
    core_profile_t prof[CORE_FN_MAX];
    core_state_t st, before;
    core_output_t out;
    int64_t now;
    uint64_t steps;
    uint32_t core_alive;
    /* queue */
    sim_queue_t q;
    /* world: runtime (S-7) */
    uint32_t image_present, container_created, cand_running, cand_contained, cand_priority, cand_cpu, prev_removed;
    int64_t running_since;
    sim_eff_t eff[SIM_EFF_MAX];
    /* world: proxy (S-9), mode (S-16), evidence (S-11 … S-14) */
    sim_proxy_t proxy;
    uint32_t mode, mode_seq;
    int64_t mode_ts;
    int64_t fn_last_ts[CORE_FN_MAX];
    uint32_t fault_on[SIM_FAULT_MAX];    /* the fault is active */
    uint32_t fault_sched[SIM_FAULT_MAX]; /* its activation is scheduled */
    uint32_t fault_fl[SIM_FAULT_MAX];    /* its F line was written */
    int64_t fault_at[SIM_FAULT_MAX];
    /* journal (S-17, S-18) */
    uint8_t jbuf[SIM_J_MAX];
    size_t jlen, durable_len, sync_len;
    uint8_t boot[J_BOOT_ID_LEN];
    j_writer_t jw;
    j_sync_t js;
    uint32_t sync_busy, sync_stalled, sync_hi;
    uint32_t nwritten; /* records passed to the durability gate (one I/O thread: none while a sync runs) */
    uint32_t nj;
    core_jrec_t jrec[SIM_JREC_MAX];
    uint32_t jstate[SIM_JREC_MAX];
    size_t jend[SIM_JREC_MAX];
    /* crash bookkeeping */
    uint32_t switch_done_rec;
    int64_t terminal_at;
    /* reaction window (S-34) */
    uint32_t win_on;
    uint32_t crash_armed; /* CP-8: the crash item is queued */
    /* trace */
    core_trace_t tr;
    uint64_t trace_lines;
    sim_result_t res;
} sim_t;

/* run one simulation; the trace goes to trace[0 … cap-1] (NUL-terminated); *res receives the result.
 * scenario_id is only written into the trace header. Returns res->err. */
int sim_run(sim_t *s, const char *scenario_id, const sim_setup_t *su, const core_manifest_t man[SIM_MF_COUNT],
            uint64_t seed, uint32_t policy, char *trace, size_t cap, sim_result_t *res);

/* S-19: read buf[0 … len-1] with the real reader and check that its entries are exactly the n records jrec[] (with
 * their states), rendered with the SPEC §14 printer; returns 1 if they match and the stop status is CLEAN or `torn_ok`
 * allows TORN. *status receives the reader's status, *nrec the entries read. */
int sim_journal_check(const uint8_t *buf, size_t len, const core_jrec_t *jrec, const uint32_t *jstate, uint32_t n,
                      uint32_t nfn, int torn_ok, uint32_t *status, uint32_t *nrec);

const char *sim_err_name(int err);
const char *sim_model_name(uint32_t model);

#endif
