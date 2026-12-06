/* Host tests of the containment-probe logic (vehicle/diag/cp_logic.c; PROMPT 24 E3), written before cp_logic.c:
 * ability-configuration names (which of PRIORITY, SCHEDULE, SIGNAL are kept), operation names, the SchedSet verdict
 * over all threads (set and read back), and the kill tracker (first time the process no longer runs: zombie or gone). */
#include <stdint.h>
#include <string.h>
#include "../../vehicle/diag/cp_logic.h"
#include "bvtest.h"

TEST(ability_configs) {
    unsigned k = 99;
    CHECK(cp_abil_parse("planned", &k) == 0 && k == (CP_KEEP_PRIORITY | CP_KEEP_SCHEDULE | CP_KEEP_SIGNAL));
    CHECK(cp_abil_parse("nopriority", &k) == 0 && k == (CP_KEEP_SCHEDULE | CP_KEEP_SIGNAL));
    CHECK(cp_abil_parse("noschedule", &k) == 0 && k == (CP_KEEP_PRIORITY | CP_KEEP_SIGNAL));
    CHECK(cp_abil_parse("nosignal", &k) == 0 && k == (CP_KEEP_PRIORITY | CP_KEEP_SCHEDULE));
    k = 7;
    CHECK(cp_abil_parse("none", &k) == -1 && k == 7);
    CHECK(cp_abil_parse("", &k) == -1 && cp_abil_parse("Planned", &k) == -1);
}

TEST(op_names) {
    CHECK(cp_op_parse("schedset") == CP_OP_SCHEDSET);
    CHECK(cp_op_parse("kill") == CP_OP_KILL);
    CHECK(cp_op_parse("killall") == CP_OP_NONE && cp_op_parse("") == CP_OP_NONE);
}

TEST(schedset_verdict) {
    int rc_ok[2] = {0, 0}, pr_ok[2] = {1, 1};
    CHECK(cp_schedset_verdict(2, rc_ok, pr_ok, 1) == -1);              /* all set and read back */
    int rc_bad[2] = {0, 1}, pr_bad[2] = {1, 60};
    CHECK(cp_schedset_verdict(2, rc_bad, pr_bad, 1) == 1);             /* index of the first failed thread */
    int pr_rb[2] = {1, 60};
    CHECK(cp_schedset_verdict(2, rc_ok, pr_rb, 1) == 1);               /* set rc 0 but readback differs */
    CHECK(cp_schedset_verdict(0, rc_ok, pr_ok, 1) == 0);               /* no thread enumerated: failure */
}

TEST(kill_tracker) {
    cp_kill k;
    cp_kill_init(&k, 1000);
    CHECK(k.t_zombie == -1 && k.t_gone == -1 && cp_kill_done(&k) == -1);
    cp_kill_obs(&k, 1500, CP_ALIVE);
    CHECK(cp_kill_done(&k) == -1 && k.polls == 1);
    cp_kill_obs(&k, 2500, CP_ZOMBIE);
    cp_kill_obs(&k, 3500, CP_ZOMBIE);
    CHECK(k.t_zombie == 2500 && k.t_gone == -1 && cp_kill_done(&k) == 2500);
    cp_kill_obs(&k, 4500, CP_GONE);
    cp_kill_obs(&k, 5500, CP_GONE);
    CHECK(k.t_gone == 4500 && cp_kill_done(&k) == 2500 && k.polls == 5);
    cp_kill k2;                                                        /* gone without a zombie observation */
    cp_kill_init(&k2, 0);
    cp_kill_obs(&k2, 900, CP_GONE);
    CHECK(k2.t_zombie == -1 && k2.t_gone == 900 && cp_kill_done(&k2) == 900);
}

int main(void) {
    RUN(ability_configs);
    RUN(op_names);
    RUN(schedset_verdict);
    RUN(kill_tracker);
    DONE();
}
