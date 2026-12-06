/* vehicle/diag/cp_logic.h: pure logic of the containment probe (PROMPT 24 E3; plan §4A.7, §5.2, §7.2). No clock, no
 * I/O, no OS calls. Ability configurations: which of PROCMGR_AID_PRIORITY, PROCMGR_AID_SCHEDULE and
 * PROCMGR_AID_SIGNAL the probe keeps (the rest are denied); "planned" keeps all three. Operations: SchedSet of every
 * thread of the target to a priority, or kill(). The kill tracker records the first observation of a zombie, the
 * first observation that the process is gone (ESRCH), and "done" = the first time the process no longer runs. */
#ifndef CP_LOGIC_H
#define CP_LOGIC_H
#include <stdint.h>

#define CP_KEEP_PRIORITY 1u
#define CP_KEEP_SCHEDULE 2u
#define CP_KEEP_SIGNAL 4u
enum { CP_OP_NONE = 0, CP_OP_SCHEDSET = 1, CP_OP_KILL = 2 };
enum { CP_ALIVE = 0, CP_ZOMBIE = 1, CP_GONE = 2 };

typedef struct {
    int64_t t_start, t_zombie, t_gone; /* -1 = not observed */
    uint32_t polls;
} cp_kill;

int cp_abil_parse(const char *name, unsigned *keep); /* 0 and *keep set; -1 unknown (keep unchanged) */
int cp_op_parse(const char *name);                    /* CP_OP_* */
/* -1 if n > 0 and every thread i has set_rc[i] == 0 and after_prio[i] == want; else the index of the first failed
 * thread (0 when n == 0) */
int cp_schedset_verdict(int n, const int *set_rc, const int *after_prio, int want);
void cp_kill_init(cp_kill *k, int64_t t_start);
void cp_kill_obs(cp_kill *k, int64_t t, int state);
int64_t cp_kill_done(const cp_kill *k); /* first time not running (zombie or gone), -1 if not yet */
#endif
