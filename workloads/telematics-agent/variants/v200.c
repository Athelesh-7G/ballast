/* workloads/telematics-agent/variants/v200.c: telematics-agent 2.0.0 (A11). Build-time values only; all logic is in
 * ../agent.c and ../ta_logic.c. Data version 2: v1 -> v2 cache migration at start (v1 read-only use; docs/CANDIDATES.md). */
#define TA_VERSION "2.0.0"
#define TA_HAS_WORKER 0
#define TA_BUSY_DEFAULT_US 0
#define TA_DATA_VERSION 2
#include "../agent.c"
