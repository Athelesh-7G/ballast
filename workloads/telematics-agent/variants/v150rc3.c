/* workloads/telematics-agent/variants/v150rc3.c: telematics-agent 1.5.0-rc3 (A9). Build-time values only; all logic is in
 * ../agent.c and ../ta_logic.c. TA_BUSY_DEFAULT_US is the declared worker busy time per period: 2500 us, chosen by the
 * A13 rc3 ladder (PROMPT 22 W4: smallest busy_us with >= 1 warning per trial at the frozen warn_us 3100 and 0 misses,
 * confirmed in 2 more trials) with the P-A13-1 period 10050 us given by the configuration (--worker-period-us). */
#define TA_VERSION "1.5.0-rc3"
#define TA_HAS_WORKER 1
#define TA_BUSY_DEFAULT_US 2500
#include "../agent.c"
