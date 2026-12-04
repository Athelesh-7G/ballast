/* workloads/telematics-agent/variants/v150rc4.c: telematics-agent 1.5.0-rc4 (A11). Build-time values only; all logic is in
 * ../agent.c and ../ta_logic.c. Declared fault: one fatal line, then abort() at startup, before any request (docs/CANDIDATES.md). */
#define TA_VERSION "1.5.0-rc4"
#define TA_HAS_WORKER 0
#define TA_BUSY_DEFAULT_US 0
#define TA_FAULT 1 /* TA_FAULT_ABORT_ON_START */
#include "../agent.c"
