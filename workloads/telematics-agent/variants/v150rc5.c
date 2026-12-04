/* workloads/telematics-agent/variants/v150rc5.c: telematics-agent 1.5.0-rc5 (A11). Build-time values only; all logic is in
 * ../agent.c and ../ta_logic.c. Declared fault: serves, but GET /health always answers 503 {"ready":false,"reason":"not_ready"}. */
#define TA_VERSION "1.5.0-rc5"
#define TA_HAS_WORKER 0
#define TA_BUSY_DEFAULT_US 0
#define TA_FAULT 2 /* TA_FAULT_NEVER_READY */
#include "../agent.c"
