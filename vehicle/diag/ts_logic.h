/* vehicle/diag/ts_logic.h: pure logic of the A8d guest tick tool (no clock, no I/O). */
#ifndef TS_LOGIC_H
#define TS_LOGIC_H
#include <stdint.h>

#define TS_MIN_NS 10000u    /* 10 µs  [ASSUMPTION] lower bound accepted by the tool */
#define TS_MAX_NS 10000000u /* 10 ms  [ASSUMPTION] upper bound accepted by the tool */

enum { TS_PARSE_OK = 0, TS_PARSE_BAD = -1, TS_PARSE_RANGE = -2 };
/* Decimal digits only; TS_MIN_NS <= value <= TS_MAX_NS; *out written only on TS_PARSE_OK. */
int ts_parse_ns(const char *s, uint32_t *out);

enum { TS_EXACT = 0, TS_UNCHANGED = 1, TS_OTHER = 2 };
/* requested vs the period read back after the set call (old = read back before it):
 * EXACT if now == requested; UNCHANGED if now == old != requested; OTHER otherwise (e.g. rounded). */
int ts_verdict(uint32_t requested, uint32_t old, uint32_t now);
const char *ts_verdict_name(int v);
#endif
