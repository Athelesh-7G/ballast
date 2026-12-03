/* workloads/telematics-agent/variants/v150rc3.c: telematics-agent 1.5.0-rc3 (A9). Build-time values only; all logic is in
 * ../agent.c and ../ta_logic.c. TA_BUSY_DEFAULT_US is the declared worker busy time per 10000 us period
 * [ASSUMPTION], tuned in A13 from C0 and R0 data (a run-time argument). */
#define TA_VERSION "1.5.0-rc3"
#define TA_HAS_WORKER 1
#define TA_BUSY_DEFAULT_US 3500
#include "../agent.c"
