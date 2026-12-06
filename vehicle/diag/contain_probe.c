/* vehicle/diag/contain_probe.c: containment probe (PROMPT 24 E3; plan §4A.7, §5.2, §7.2). Diagnostic, not the
 * supervisor. Run as root on the target:
 *   contain_probe --run-id ID --op schedset|kill --pid PID --abilities planned|nopriority|noschedule|nosignal
 *                 --cpu N --prio P [--to-prio Q] [--gone-timeout-ms T]
 * 1. Places itself like the planned supervisor: runmask and inherit mask CPU N, SCHED_FIFO P, read back (bvq_place,
 *    with the abilities root starts with; P > 63 needs PROCMGR_AID_PRIORITY, A6).
 * 2. Ability configuration, ONE procmgr_ability() call, printed verbatim: every one of PROCMGR_AID_PRIORITY,
 *    PROCMGR_AID_SCHEDULE, PROCMGR_AID_SIGNAL that the configuration keeps is ADN_ROOT|AOP_ALLOW|AOP_LOCK; every one it
 *    removes is ADN_ROOT|ADN_NONROOT|AOP_DENY|AOP_LOCK ("planned" keeps all three, as plan §5.2 keeps PRIORITY and
 *    SCHEDULE explicitly and §7.2 escalates to a direct kill()).
 * 3. Untimed: the target's uid/euid and thread list (policy, priority) for the record.
 * 4. Timed operation (CLOCK_MONOTONIC us before and after):
 *    schedset: open /proc/<pid>/as, enumerate threads (devctl DCMD_PROC_TIDSTATUS), SchedSet(pid, tid, SCHED_NOCHANGE,
 *              priority Q, default 1) for each, read every thread back with SchedGet; done = after the readback.
 *    kill:     kill(pid, SIGKILL), then poll every 1 ms (nanosleep; the 1 ms tick bounds the resolution) until the
 *              process is a zombie (DCMD_PROC_INFO flags _NTO_PF_ZOMBIE, on an fd opened before the kill) or gone
 *              (kill(pid, 0) -> ESRCH), at most T ms (default 5000); done = the first observation that it no longer
 *              runs; zombie and gone times are both printed.
 * Output: key=value lines on stdout (contain-analyze.py parses them). Exit 0 = the probe ran (whatever the operation's
 * result: op_result=OK or FAIL with the exact error); 2 = usage; 3 = placement failed; 4 = ability call failed. */
#define _QNX_SOURCE
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/procfs.h>
#include <sys/procmgr.h>
#include <time.h>
#include <unistd.h>
#include "../common/bv_qnx.h"
#include "cp_logic.h"

#define MAXT 64

static const char *pol(int p) { return p == SCHED_FIFO ? "FIFO" : p == SCHED_RR ? "RR" : p == SCHED_OTHER ? "OTHER" : p == SCHED_SPORADIC ? "SPORADIC" : "?"; }
static const char *en(int e) { return e ? strerror(e) : "EOK"; }

static const char *arg_s(int argc, char **argv, const char *k) {
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], k)) return argv[i + 1];
    return NULL;
}

static long arg_l(int argc, char **argv, const char *k, long def, int *ok) {
    const char *s = arg_s(argc, argv, k);
    if (!s) return def;
    char *e;
    long v = strtol(s, &e, 10);
    if (*e || e == s) *ok = 0;
    return v;
}

static int ability(unsigned keep, char *txt, size_t n) {
    const unsigned A = PROCMGR_ADN_ROOT | PROCMGR_AOP_ALLOW | PROCMGR_AOP_LOCK;
    const unsigned D = PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK;
    unsigned p = ((keep & CP_KEEP_PRIORITY) ? A : D) | PROCMGR_AID_PRIORITY;
    unsigned s = ((keep & CP_KEEP_SCHEDULE) ? A : D) | PROCMGR_AID_SCHEDULE;
    unsigned g = ((keep & CP_KEEP_SIGNAL) ? A : D) | PROCMGR_AID_SIGNAL;
    const char *as = "ADN_ROOT|AOP_ALLOW|AOP_LOCK", *ds = "ADN_ROOT|ADN_NONROOT|AOP_DENY|AOP_LOCK";
    int rc = procmgr_ability(0, p, s, g, PROCMGR_AID_EOL);
    snprintf(txt, n, "procmgr_ability(0, %s|AID_PRIORITY, %s|AID_SCHEDULE, %s|AID_SIGNAL, EOL) rc=%d(%s)",
             (keep & CP_KEEP_PRIORITY) ? as : ds, (keep & CP_KEEP_SCHEDULE) ? as : ds, (keep & CP_KEEP_SIGNAL) ? as : ds, rc,
             en(rc));
    return rc;
}

/* enumerate threads through an open /proc/<pid>/as fd: tids[], policies[], prios[]; returns count; *err the stop rc */
static int threads(int fd, int *tids, int *pols, int *prios, int *err) {
    int n = 0;
    procfs_status st;
    *err = EOK;
    for (int tid = 1; n < MAXT; tid = (int)st.tid + 1) {
        memset(&st, 0, sizeof st);
        st.tid = tid;
        int rc = devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof st, NULL);
        if (rc != EOK) {
            *err = rc;
            break;
        }
        tids[n] = (int)st.tid;
        pols[n] = st.policy;
        prios[n] = st.priority;
        n++;
    }
    return n;
}

static void sleep_ms1(void) {
    struct timespec ts = {0, 1000000};
    nanosleep(&ts, NULL);
}

int main(int argc, char **argv) {
    int ok = 1;
    const char *run_id = arg_s(argc, argv, "--run-id"), *ops = arg_s(argc, argv, "--op"), *abs_ = arg_s(argc, argv, "--abilities");
    long pid = arg_l(argc, argv, "--pid", -1, &ok), cpu = arg_l(argc, argv, "--cpu", -1, &ok);
    long prio = arg_l(argc, argv, "--prio", -1, &ok), to = arg_l(argc, argv, "--to-prio", 1, &ok);
    long gto = arg_l(argc, argv, "--gone-timeout-ms", 5000, &ok);
    unsigned keep = 0;
    int op = ops ? cp_op_parse(ops) : CP_OP_NONE;
    if (!ok || !run_id || op == CP_OP_NONE || !abs_ || cp_abil_parse(abs_, &keep) || pid < 2 || cpu < 0 || cpu > 31 || prio < 1 ||
        prio > 255 || to < 1 || to > 63 || gto < 1 || gto > 60000) {
        fprintf(stderr, "usage: contain_probe --run-id ID --op schedset|kill --pid PID --abilities planned|nopriority|noschedule|nosignal "
                        "--cpu N --prio P [--to-prio Q] [--gone-timeout-ms T]\n");
        return 2;
    }
    char boot[40];
    bvq_boot_id(boot);
    printf("contain_probe run=%s boot_id=%s euid=%d op=%s abilities=%s pid=%ld\n", run_id, boot, (int)geteuid(), ops, abs_, pid);
    char place[256];
    int prc = bvq_place((int)cpu, (int)prio, place, sizeof place);
    printf("placement=%s\n", place);
    if (prc) {
        printf("op_result=NOT-RUN reason=placement\n");
        return 3;
    }
    char atxt[256];
    int arc = ability(keep, atxt, sizeof atxt);
    printf("abilities_call=%s\n", atxt);
    if (arc) {
        printf("op_result=NOT-RUN reason=ability_call\n");
        return 4;
    }

    /* untimed record of the target */
    char path[64];
    snprintf(path, sizeof path, "/proc/%ld/as", pid);
    int tids[MAXT], pols[MAXT], prios[MAXT], terr = EOK;
    int fd0 = open(path, O_RDONLY);
    int oerr0 = fd0 < 0 ? errno : EOK;
    procfs_info info;
    memset(&info, 0, sizeof info);
    int irc = fd0 >= 0 ? devctl(fd0, DCMD_PROC_INFO, &info, sizeof info, NULL) : oerr0;
    printf("target open_rc=%d(%s) info_rc=%d(%s) uid=%d euid=%d num_threads=%u flags=0x%x\n", oerr0, en(oerr0), irc, en(irc),
           (int)info.uid, (int)info.euid, info.num_threads, info.flags);
    int n0 = fd0 >= 0 ? threads(fd0, tids, pols, prios, &terr) : 0;
    for (int i = 0; i < n0; i++) printf("before tid=%d policy=%s prio=%d\n", tids[i], pol(pols[i]), prios[i]);
    printf("before threads=%d end_rc=%d(%s)\n", n0, terr, en(terr));

    if (op == CP_OP_SCHEDSET) {
        if (fd0 >= 0) close(fd0);
        int st_rc[MAXT], after[MAXT], apol[MAXT], n = 0, oerr = EOK, eerr = EOK;
        int64_t t0 = bvq_now_us();
        int fd = open(path, O_RDONLY);
        if (fd < 0) oerr = errno;
        if (fd >= 0) {
            n = threads(fd, tids, pols, prios, &eerr);
            for (int i = 0; i < n; i++) {
                struct sched_param sp;
                memset(&sp, 0, sizeof sp);
                sp.sched_priority = (int)to;
                st_rc[i] = SchedSet((pid_t)pid, tids[i], SCHED_NOCHANGE, &sp) == -1 ? errno : EOK;
            }
            for (int i = 0; i < n; i++) {
                struct sched_param sp;
                int g = SchedGet((pid_t)pid, tids[i], &sp);
                apol[i] = g == -1 ? -errno : g;
                after[i] = g == -1 ? -1 : sp.sched_priority;
            }
            close(fd);
        }
        int64_t t1 = bvq_now_us();
        for (int i = 0; i < n; i++)
            printf("thread tid=%d before_policy=%s before_prio=%d set_rc=%d(%s) after_policy=%s after_prio=%d%s%s\n", tids[i], pol(pols[i]),
                   prios[i], st_rc[i], en(st_rc[i]), apol[i] < 0 ? "ERR" : pol(apol[i]), after[i], apol[i] < 0 ? " readback_err=" : "",
                   apol[i] < 0 ? strerror(-apol[i]) : "");
        int v = cp_schedset_verdict(n, st_rc, after, (int)to);
        printf("schedset open_rc=%d(%s) threads=%d enum_end_rc=%d(%s) to_prio=%ld\n", oerr, en(oerr), n, eerr, en(eerr), to);
        if (v < 0)
            printf("op_result=OK\n");
        else if (n == 0)
            printf("op_result=FAIL op_error=%s step=%s\n", oerr ? en(oerr) : en(eerr), oerr ? "open" : "enumerate");
        else if (st_rc[v])
            printf("op_result=FAIL op_error=%s step=SchedSet tid=%d\n", en(st_rc[v]), tids[v]);
        else
            printf("op_result=FAIL op_error=readback_prio_%d step=SchedGet tid=%d\n", after[v], tids[v]);
        printf("t_start_us=%" PRId64 " t_done_us=%" PRId64 " op_us=%" PRId64 "\n", t0, t1, t1 - t0);
        return 0;
    }

    /* kill */
    cp_kill k;
    int64_t t0 = bvq_now_us();
    int krc = kill((pid_t)pid, SIGKILL) == -1 ? errno : EOK;
    cp_kill_init(&k, t0);
    int64_t limit = t0 + gto * 1000;
    int timeout = 0;
    if (krc == EOK) {
        for (;;) {
            int64_t t = bvq_now_us();
            int state = CP_ALIVE;
            if (kill((pid_t)pid, 0) == -1 && errno == ESRCH)
                state = CP_GONE;
            else if (fd0 >= 0) {
                procfs_info in2;
                memset(&in2, 0, sizeof in2);
                int r2 = devctl(fd0, DCMD_PROC_INFO, &in2, sizeof in2, NULL);
                if (r2 == EOK && (in2.flags & _NTO_PF_ZOMBIE)) state = CP_ZOMBIE;
                if (r2 == ESRCH) state = CP_GONE;
            }
            cp_kill_obs(&k, t, state);
            if (k.t_gone >= 0) break;
            if (t > limit) {
                timeout = 1;
                break;
            }
            sleep_ms1();
        }
    }
    if (fd0 >= 0) close(fd0);
    int64_t done = cp_kill_done(&k);
    printf("kill sig=%d(SIGKILL) rc=%d(%s)\n", SIGKILL, krc, en(krc));
    printf("kill_track t_zombie_us=%" PRId64 " t_gone_us=%" PRId64 " polls=%u timeout=%d timeout_ms=%ld poll_interval=1ms(nanosleep)\n",
           k.t_zombie, k.t_gone, k.polls, timeout, gto);
    if (krc)
        printf("op_result=FAIL op_error=%s step=kill\n", en(krc));
    else if (done < 0)
        printf("op_result=FAIL op_error=still_running_after_%ldms step=wait\n", gto);
    else
        printf("op_result=OK\n");
    printf("t_start_us=%" PRId64 " t_done_us=%" PRId64 " op_us=%" PRId64 " zombie_us=%" PRId64 " gone_us=%" PRId64 "\n", t0, done,
           done >= 0 ? done - t0 : -1, k.t_zombie >= 0 ? k.t_zombie - t0 : -1, k.t_gone >= 0 ? k.t_gone - t0 : -1);
    return 0;
}
