/* vehicle/diag/spinhot.c: A8c keep-hot companion (diagnostic only; not a proposed mitigation).
 *   spinhot --cpu N --prio P --max-s S
 * Pins itself to guest CPU N at SCHED_FIFO P (both read back; the readback line is printed once, before spinning)
 * and spins until SIGTERM/SIGINT, so that vCPU never halts. Safety bound: it also stops by itself after S seconds,
 * so it can never be left behind. Exit 0 = stopped; 2 = usage; 3 = placement failed. */
#define _QNX_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../common/bv_qnx.h"

static volatile int stop;

static long arg_l(int argc, char **argv, const char *k, int *ok) {
    for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], k)) { char *e; long v = strtol(argv[i + 1], &e, 10); if (*e) *ok = 0; return v; }
    *ok = 0;
    return 0;
}

int main(int argc, char **argv) {
    int ok = 1;
    long cpu = arg_l(argc, argv, "--cpu", &ok), prio = arg_l(argc, argv, "--prio", &ok), maxs = arg_l(argc, argv, "--max-s", &ok);
    if (!ok || cpu < 0 || cpu > 31 || prio < 1 || prio > 255 || maxs < 1 || maxs > 3600) {
        fprintf(stderr, "usage: spinhot --cpu N --prio P --max-s S\n");
        return 2;
    }
    char place[256];
    if (bvq_place((int)cpu, (int)prio, place, sizeof place)) { fprintf(stderr, "spinhot: placement failed: %s\n", place); return 3; }
    printf("spinhot placement=%s\n", place);
    fflush(stdout);
    bvq_install_stop_handler(&stop);
    int64_t end = bvq_now_us() + (int64_t)maxs * 1000000;
    volatile uint64_t n = 0;
    while (!stop) {
        for (int i = 0; i < 100000; i++) n++;
        if (bvq_now_us() >= end) break;
    }
    printf("spinhot stopped by %s\n", stop ? "signal" : "max-s");
    return 0;
}
