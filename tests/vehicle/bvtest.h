/* Minimal host test helpers for the A8 vehicle harness. */
#ifndef BVTEST_H
#define BVTEST_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int bvt_fail, bvt_checks;
#define CHECK(c)                                                                     \
    do {                                                                             \
        bvt_checks++;                                                                \
        if (!(c)) { bvt_fail++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } \
    } while (0)
#define CHECK_NEAR(a, b, tol)                                                                                   \
    do {                                                                                                        \
        bvt_checks++;                                                                                           \
        double _a = (a), _b = (b);                                                                              \
        if (!(fabs(_a - _b) <= (tol))) { bvt_fail++; fprintf(stderr, "FAIL %s:%d: %s=%.12g vs %s=%.12g (tol %g)\n", __FILE__, __LINE__, #a, _a, #b, _b, (double)(tol)); } \
    } while (0)
#define TEST(name) static void name(void)
#define RUN(name) do { int _f = bvt_fail; name(); printf("%s %s\n", bvt_fail == _f ? "ok  " : "FAIL", #name); } while (0)
#define DONE() do { printf("%s: %d checks, %d failed\n", __FILE__, bvt_checks, bvt_fail); return bvt_fail ? 1 : 0; } while (0)

#endif
