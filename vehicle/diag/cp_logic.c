/* vehicle/diag/cp_logic.c: pure logic of the containment probe (see cp_logic.h). */
#include "cp_logic.h"
#include <string.h>

int cp_abil_parse(const char *name, unsigned *keep) {
    const unsigned all = CP_KEEP_PRIORITY | CP_KEEP_SCHEDULE | CP_KEEP_SIGNAL;
    unsigned k;
    if (!strcmp(name, "planned"))
        k = all;
    else if (!strcmp(name, "nopriority"))
        k = all & ~CP_KEEP_PRIORITY;
    else if (!strcmp(name, "noschedule"))
        k = all & ~CP_KEEP_SCHEDULE;
    else if (!strcmp(name, "nosignal"))
        k = all & ~CP_KEEP_SIGNAL;
    else
        return -1;
    *keep = k;
    return 0;
}

int cp_op_parse(const char *name) {
    if (!strcmp(name, "schedset")) return CP_OP_SCHEDSET;
    if (!strcmp(name, "kill")) return CP_OP_KILL;
    return CP_OP_NONE;
}

int cp_schedset_verdict(int n, const int *set_rc, const int *after_prio, int want) {
    if (n <= 0) return 0;
    for (int i = 0; i < n; i++)
        if (set_rc[i] != 0 || after_prio[i] != want) return i;
    return -1;
}

void cp_kill_init(cp_kill *k, int64_t t_start) {
    k->t_start = t_start;
    k->t_zombie = -1;
    k->t_gone = -1;
    k->polls = 0;
}

void cp_kill_obs(cp_kill *k, int64_t t, int state) {
    k->polls++;
    if (state == CP_ZOMBIE && k->t_zombie < 0) k->t_zombie = t;
    if (state == CP_GONE && k->t_gone < 0) k->t_gone = t;
}

int64_t cp_kill_done(const cp_kill *k) {
    if (k->t_zombie >= 0 && (k->t_gone < 0 || k->t_zombie <= k->t_gone)) return k->t_zombie;
    return k->t_gone;
}
