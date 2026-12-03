/* vmode: vehicle-mode test tool (plan §13 A). The only writer of the mode-request section; the plant
 * applies the request on its next wake and publishes mode + mode_seq.
 *   vmode --params FILE set PARKED|DRIVE   write a request, then wait (bounded) for the plant to publish it
 *   vmode --params FILE get                print the mode the plant publishes
 * Exit: 0 ok; 2 usage; 4 region; 6 plant did not confirm within attach_timeout. */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../common/bv_mode.h"
#include "../common/bv_qnx.h"

int main(int argc, char **argv) {
    if (!((argc == 5 && !strcmp(argv[1], "--params") && !strcmp(argv[3], "set")) || (argc == 4 && !strcmp(argv[1], "--params") && !strcmp(argv[3], "get")))) {
        fprintf(stderr, "usage: vmode --params FILE set PARKED|DRIVE | vmode --params FILE get\n");
        return 2;
    }
    int want = -1;
    if (argc == 5 && (want = bv_mode_parse(argv[4])) < 0) { fprintf(stderr, "vmode: mode must be PARKED or DRIVE\n"); return 2; }
    bv_params P;
    char sha[80], err[256];
    if (bvq_load_params(argv[2], &P, sha, err, sizeof err)) { fprintf(stderr, "vmode: params: %s\n", err); return 2; }
    bv_region *R;
    if (bvq_region_attach(&R, (uint32_t)P.ring_capacity, P.region_attach_timeout_us, err, sizeof err)) { fprintf(stderr, "vmode: %s\n", err); return 4; }
    bv_plant_state ps;
    if (want < 0) {
        int rc = bv_sec_read(&R->plant, &ps, sizeof ps, BV_SEQ_RETRIES, NULL);
        if (rc != BV_READ_OK) { printf("vmode: plant state %s\n", rc == BV_READ_INVALID ? "INVALID (not yet published)" : "UNAVAILABLE"); return 6; }
        printf("vmode: mode=%s mode_seq=%lld plant_ts_us=%lld\n", bv_mode_name(ps.mode), (long long)ps.mode_seq, (long long)ps.plant_ts_us);
        return 0;
    }
    bv_mode_req req = {0, 0};
    uint64_t g = 0;
    if (bv_sec_read(&R->mode, &req, sizeof req, BV_SEQ_RETRIES, &g) != BV_READ_OK) req.req_seq = 0;
    req.mode = want;
    req.req_seq++;
    int64_t t_req = bvq_now_us();
    bv_sec_set_alive(&R->mode, 1);
    bv_sec_write(&R->mode, &req, sizeof req);
    int64_t end = t_req + P.attach_timeout_us;
    for (;;) {
        if (bv_sec_read(&R->plant, &ps, sizeof ps, BV_SEQ_RETRIES, NULL) == BV_READ_OK && ps.mode == want && ps.plant_ts_us >= t_req) {
            printf("vmode: set %s req_seq=%lld at %lld us; plant published mode=%s mode_seq=%lld at plant_ts_us=%lld (+%lld us)\n", argv[4],
                   (long long)req.req_seq, (long long)t_req, bv_mode_name(ps.mode), (long long)ps.mode_seq, (long long)ps.plant_ts_us,
                   (long long)(ps.plant_ts_us - t_req));
            return 0;
        }
        if (bvq_now_us() >= end) { printf("vmode: set %s req_seq=%lld: plant did not confirm within %lld us\n", argv[4], (long long)req.req_seq, (long long)P.attach_timeout_us); return 6; }
        struct timespec d = {.tv_sec = 0, .tv_nsec = 1000000};
        nanosleep(&d, NULL);
    }
}
