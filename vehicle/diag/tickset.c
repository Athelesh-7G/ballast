/* vehicle/diag/tickset.c: A8d guest system-tick tool (diagnostic; root on the target).
 *   tickset --show            print ClockPeriod(CLOCK_REALTIME) and clock_getres(CLOCK_MONOTONIC)
 *   tickset --set NS          set the system tick to NS ns with ClockPeriod(CLOCK_REALTIME, ...)
 *   tickset --restore [NS]    set it back to NS (default 1000000 ns, the recorded original)
 * Every set ALWAYS reads back the period before and after (ClockPeriod get) and clock_getres, and prints one line:
 *   tickset mode=set|restore requested_nsec=.. old_nsec=.. new_nsec=.. getres_before_ns=.. getres_after_ns=..
 *           set_rc=.. set_errno=.. (text) verdict=EXACT|UNCHANGED|OTHER|REFUSED
 * Exit: 0 EXACT; 4 applied but not exactly the requested value (OTHER) or nothing changed (UNCHANGED);
 *       5 the set call was refused (errno printed); 3 a readback failed; 2 usage. */
#define _QNX_SOURCE
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/neutrino.h>
#include <time.h>
#include "ts_logic.h"

static int get_period(uint32_t *ns) {
    struct _clockperiod cp;
    memset(&cp, 0, sizeof cp);
    if (ClockPeriod(CLOCK_REALTIME, NULL, &cp, 0) == -1) return errno;
    *ns = cp.nsec;
    return 0;
}

static long long getres_ns(void) {
    struct timespec r;
    if (clock_getres(CLOCK_MONOTONIC, &r) != 0) return -1;
    return (long long)r.tv_sec * 1000000000LL + r.tv_nsec;
}

static int usage(void) {
    fprintf(stderr, "usage: tickset --show | --set NS | --restore [NS]   (%u <= NS <= %u)\n", TS_MIN_NS, TS_MAX_NS);
    return 2;
}

int main(int argc, char **argv) {
    uint32_t old = 0;
    int rc;
    if (argc == 2 && !strcmp(argv[1], "--show")) {
        rc = get_period(&old);
        printf("tickset mode=show clockperiod_rc=%d clockperiod_nsec=%u getres_ns=%lld\n", rc, old, getres_ns());
        return rc ? 3 : 0;
    }
    const char *mode;
    uint32_t req = 1000000u;
    if (argc == 3 && !strcmp(argv[1], "--set")) {
        mode = "set";
        if (ts_parse_ns(argv[2], &req) != TS_PARSE_OK) return usage();
    } else if ((argc == 2 || argc == 3) && !strcmp(argv[1], "--restore")) {
        mode = "restore";
        if (argc == 3 && ts_parse_ns(argv[2], &req) != TS_PARSE_OK) return usage();
    } else {
        return usage();
    }
    if ((rc = get_period(&old)) != 0) { printf("tickset mode=%s readback_before_failed errno=%d (%s)\n", mode, rc, strerror(rc)); return 3; }
    long long gr0 = getres_ns();
    struct _clockperiod np;
    memset(&np, 0, sizeof np);
    np.nsec = req;
    np.fract = 0;
    int src = ClockPeriod(CLOCK_REALTIME, &np, NULL, 0);
    int serr = src == -1 ? errno : 0;
    uint32_t now = 0;
    int r2 = get_period(&now);
    long long gr1 = getres_ns();
    const char *v = serr ? "REFUSED" : r2 ? "READBACK_FAILED" : ts_verdict_name(ts_verdict(req, old, now));
    printf("tickset mode=%s requested_nsec=%u old_nsec=%u new_nsec=%u getres_before_ns=%lld getres_after_ns=%lld set_rc=%d set_errno=%d (%s) verdict=%s\n",
           mode, req, old, now, gr0, gr1, src, serr, serr ? strerror(serr) : "EOK", v);
    if (serr) return 5;
    if (r2) return 3;
    return ts_verdict(req, old, now) == TS_EXACT ? 0 : 4;
}
