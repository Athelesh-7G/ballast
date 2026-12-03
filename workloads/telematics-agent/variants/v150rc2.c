/* workloads/telematics-agent/variants/v150rc2.c: telematics-agent 1.5.0-rc2 (A9). Build-time values only; all logic is in
 * ../agent.c and ../ta_logic.c. TA_BUSY_DEFAULT_US is the declared worker busy time per 10000 us period
 * (plan §316 gate pattern 6 ms per 10 ms; user decision 2026-12-03). */
#define TA_VERSION "1.5.0-rc2"
#define TA_HAS_WORKER 1
#define TA_BUSY_DEFAULT_US 6000
#include "../agent.c"
