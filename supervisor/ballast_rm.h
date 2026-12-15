/* supervisor/ballast_rm.h: the /dev/ballast read-only resource manager of the live supervisor (PROMPT 30, E1).
 * Interface between the supervisor's main (5 ms tick, FIFO 70) thread and the resource-manager thread.
 * The main thread never blocks here: brm_event / brm_journal append to a main-thread-only pending ring, and
 * brm_publish copies the status and the pending lines into the shared snapshot only if pthread_mutex_trylock succeeds
 * (otherwise it keeps them for the next tick). The resource-manager thread holds the mutex only for a memcpy. */
#ifndef BALLAST_RM_H
#define BALLAST_RM_H

#include <stdint.h>

#define BRM_LINE 240

typedef struct {
    char run_id[80], policy[16], state[24], cand_version[40], prev_version[40], cand_name[64], prev_name[64], prev_id[72];
    char last_decision[24], last_reason[40], backend[8];
    uint32_t placement_cpu, placement_mask, recovered, terminal, durable_rec, journal_broken;
    int32_t cand_pid, sup_pid;
    uint64_t steps, gw_cycles, gw_late, gw_warn, late_since_start, warn_since_start, late_before_decision,
        cycles_after_contain, late_after_contain, warn_after_contain, tick_overruns, rm_publish_skipped;
    int64_t mono_us, t_us;
} brm_status_t;

/* main thread, at startup: attach /dev/ballast/{status,journal,events} and start the thread (SCHED_OTHER prio,
 * inherits the caller's runmask). Returns 0 or an errno value; on failure the supervisor runs without it. */
int brm_start(int prio);
void brm_event(const char *line);   /* main thread only */
void brm_journal(const char *line); /* main thread only */
/* main thread only; never blocks. Returns 1 if published, 0 if the lock was busy (counted in rm_publish_skipped). */
int brm_publish(brm_status_t *s);

#endif
