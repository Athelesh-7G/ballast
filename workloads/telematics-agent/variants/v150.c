/* workloads/telematics-agent/variants/v150.c: telematics-agent 1.5.0 (A9). Build-time values only; all logic is in
 * ../agent.c and ../ta_logic.c. TA_BUSY_DEFAULT_US is the declared worker busy time per 10000 us period
 * (no worker in this version). */
#define TA_VERSION "1.5.0"
#define TA_HAS_WORKER 0
#define TA_BUSY_DEFAULT_US 0
#include "../agent.c"
