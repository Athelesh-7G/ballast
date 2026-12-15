/* supervisor/ham_launch.c: register the Ballast supervisor with the QNX High Availability Manager (HAM) for R4
 * (PROMPT 28; the method of workloads/probes/ham_probe.c, which recorded HAM restarts in step A7).
 *   ham_launch hold ENTITY STOPFILE MAXS "COMMAND LINE"   ham_connect; ham_attach(ENTITY, pid -1, cmd): HAM starts the
 *       command; condition CONDABNORMALDEATH -> action restart (same command line, HREARMAFTERRESTART). This process
 *       holds the HAM connection until STOPFILE exists or MAXS seconds pass, then ham_detach (HAM must not restart
 *       again) and ham_disconnect. Prints key=value lines.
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

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "mono")) {
        printf("%" PRId64 "\n", mono_us());
        return 0;
    }
    if (argc != 6 || strcmp(argv[1], "hold")) {
        fprintf(stderr, "usage: ham_launch hold ENTITY STOPFILE MAXS \"COMMAND\" | ham_launch mono\n");
        return 2;
    }
    const char *ent = argv[2], *stopf = argv[3], *cmd = argv[5];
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
    ch = ham_condition(eh, CONDABNORMALDEATH, "abnormal_death", HREARMAFTERRESTART);
    ah = ch ? ham_action_restart(ch, "restart", cmd, HREARMAFTERRESTART) : NULL;
    printf("ham=attached entity=%s condition=%s action=%s mono_us=%" PRId64 "\n", ent, ch ? "CONDABNORMALDEATH" : "FAILED",
           ah ? "restart" : "FAILED", mono_us());
    if (!ch || !ah) {
        ham_detach(eh, 0);
        ham_disconnect(0);
        return 3;
    }
    end = mono_us() + (int64_t)maxs * 1000000;
    while (stat(stopf, &sb) != 0 && mono_us() < end) {
        struct timespec ts = {0, 100000000};
        nanosleep(&ts, NULL);
    }
    printf("ham=detach rc=%d mono_us=%" PRId64 "\n", ham_detach(eh, 0), mono_us());
    ham_disconnect(0);
    return 0;
}
