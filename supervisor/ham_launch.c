/* supervisor/ham_launch.c: register the Ballast supervisor with the QNX High Availability Manager (HAM) for R4
 * (PROMPT 28; the method of workloads/probes/ham_probe.c, which recorded HAM restarts in step A7).
 *   ham_launch hold ENTITY STOPFILE MAXS "COMMAND LINE" [EXITLOG]
 *       ham_connect; ham_attach(ENTITY, 0, pid -1, cmd, 0): HAM starts the command; condition CONDDEATH -> action
 *       restart (same command line; both HREARMAFTERRESTART), exactly as ham_probe (A4/A7) restarted a SIGKILLed
 *       victim 10/10 times. PROMPT 29: CONDABNORMALDEATH (PROMPT 28, R4 attempt 2) did not restart after SIGKILL;
 *       abnormal death is the dumper-reported kind, and SIGKILL produces no core dump [SUPPORTED INFERENCE].
 *       CONDDEATH also fires on a normal exit, so this process detaches as soon as STOPFILE exists, EXITLOG (the
 *       supervisor's event log) contains "ev=EXIT", or MAXS seconds pass (10 ms poll), then ham_disconnect. A restart
 *       that races the detach finds a terminal journal and exits with recovery_refused (no effects).
 *       Prints key=value lines.
 *   ham_launch mono                                       CLOCK_MONOTONIC in microseconds (the clock of every log). */
#include <errno.h>
#include <ha/ham.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int64_t mono_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* 1 if the file contains "ev=EXIT" (the supervisor's terminal log line) */
static int log_has_exit(const char *path)
{
    static char buf[1 << 16];
    FILE *f = fopen(path, "r");
    int found = 0;
    if (!f) return 0;
    while (fgets(buf, sizeof buf, f))
        if (strstr(buf, "ev=EXIT")) {
            found = 1;
            break;
        }
    fclose(f);
    return found;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "mono")) {
        printf("%" PRId64 "\n", mono_us());
        return 0;
    }
    if ((argc != 6 && argc != 7) || strcmp(argv[1], "hold")) {
        fprintf(stderr, "usage: ham_launch hold ENTITY STOPFILE MAXS \"COMMAND\" [EXITLOG] | ham_launch mono\n");
        return 2;
    }
    const char *ent = argv[2], *stopf = argv[3], *cmd = argv[5], *exitlog = argc == 7 ? argv[6] : NULL;
    long maxs = atol(argv[4]);
    ham_entity_t *eh;
    ham_condition_t *ch;
    ham_action_t *ah;
    struct stat sb;
    int64_t end;
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (ham_connect(0) != 0) {
        printf("ham=connect_failed errno=%s\n", strerror(errno));
        return 3;
    }
    eh = ham_attach(ent, 0, -1, cmd, 0);
    if (!eh) {
        printf("ham=attach_failed errno=%s\n", strerror(errno));
        ham_disconnect(0);
        return 3;
    }
    ch = ham_condition(eh, CONDDEATH, "death", HREARMAFTERRESTART);
    ah = ch ? ham_action_restart(ch, "restart", cmd, HREARMAFTERRESTART) : NULL;
    printf("ham=attached entity=%s condition=%s action=%s mono_us=%" PRId64 "\n", ent, ch ? "CONDDEATH" : "FAILED",
           ah ? "restart" : "FAILED", mono_us());
    if (!ch || !ah) {
        ham_detach(eh, 0);
        ham_disconnect(0);
        return 3;
    }
    end = mono_us() + (int64_t)maxs * 1000000;
    const char *why = "maxs";
    while (mono_us() < end) {
        struct timespec ts = {0, 10000000};
        if (stat(stopf, &sb) == 0) {
            why = "stopfile";
            break;
        }
        if (exitlog && log_has_exit(exitlog)) {
            why = "exit_logged";
            break;
        }
        nanosleep(&ts, NULL);
    }
    int64_t td = mono_us();
    int drc = ham_detach(eh, 0);
    printf("ham=detach rc=%d why=%s mono_us=%" PRId64 "\n", drc, why, td);
    ham_disconnect(0);
    return 0;
}
