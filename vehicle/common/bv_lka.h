/* bv_lka: lka_steer per-cycle decision (pure C11). docs/VEHICLE_HARNESS.md section 6. */
#ifndef BV_LKA_H
#define BV_LKA_H
#include <stdint.h>
#include "bv_params.h"
#include "bv_shm.h"

typedef struct {
    double delta;
    uint32_t flags;       /* BV_CMDF_STALE_PLANT, BV_CMDF_INACTIVE */
    int64_t plant_age_us; /* -1 when the plant section could not be read */
} bv_lka_out;

/* read_rc: result of bv_sec_read on the plant section. Plant input is stale when unreadable or when
 * now - plant_ts_us > max_plant_age_us (20 ms is still fresh): hold last_delta and flag. In PARKED the
 * command is 0 and flagged inactive. Otherwise the controller output. */
void bv_lka_decide(const bv_params *p, int read_rc, const bv_plant_state *ps, int64_t now_us, double last_delta, bv_lka_out *o);

/* t0 = now + lead rounded UP to a multiple of the period. */
int64_t bv_lka_t0(int64_t now_us, int64_t lead_us, int64_t period_us);

#endif
