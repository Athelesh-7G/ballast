/* vehicle/diag/ts_logic.c: pure logic of the A8d guest tick tool (see ts_logic.h). */
#include "ts_logic.h"

int ts_parse_ns(const char *s, uint32_t *out) {
    if (!s || !*s) return TS_PARSE_BAD;
    uint64_t v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9') return TS_PARSE_BAD;
        v = v * 10 + (uint64_t)(*p - '0');
        if (v > TS_MAX_NS) return TS_PARSE_RANGE; /* also stops overflow */
    }
    if (v < TS_MIN_NS) return TS_PARSE_RANGE;
    *out = (uint32_t)v;
    return TS_PARSE_OK;
}

int ts_verdict(uint32_t requested, uint32_t old, uint32_t now) {
    if (now == requested) return TS_EXACT;
    if (now == old) return TS_UNCHANGED;
    return TS_OTHER;
}

const char *ts_verdict_name(int v) {
    switch (v) {
    case TS_EXACT: return "EXACT";
    case TS_UNCHANGED: return "UNCHANGED";
    case TS_OTHER: return "OTHER";
    default: return "?";
    }
}
