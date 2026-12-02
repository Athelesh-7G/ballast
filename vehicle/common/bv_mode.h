/* bv_mode: vehicle-mode request handling (pure C11). vmode writes the request section; vehicle_plant
 * applies a new request on its next wake and publishes mode + mode_seq. docs/VEHICLE_HARNESS.md section 5. */
#ifndef BV_MODE_H
#define BV_MODE_H
#include <stdint.h>
#include "bv_shm.h"

/* "PARKED" -> BV_MODE_PARKED, "DRIVE" -> BV_MODE_DRIVE, else -1. */
int bv_mode_parse(const char *s);
const char *bv_mode_name(int64_t m);

typedef struct {
    int64_t mode, mode_seq;
    uint64_t last_req_gen;
    int64_t rejected; /* requests with an invalid mode value */
} bv_mode_state;

void bv_mode_init(bv_mode_state *m, int64_t initial_mode);
/* read_rc/gen/req: the plant's read of the request section. A request with a generation not yet seen and
 * a valid mode changes the mode (mode_seq + 1 only if the mode actually changes). Returns 1 if changed. */
int bv_mode_apply(bv_mode_state *m, int read_rc, uint64_t gen, const bv_mode_req *req);

#endif
