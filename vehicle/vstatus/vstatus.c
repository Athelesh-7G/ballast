/* vstatus: read-only status reader of the harness region (A11 Task 2.4 / Task 7). Never writes to the region: the
 * object is opened O_RDONLY and mapped PROT_READ; every read uses the host-tested readers (bv_region_validate,
 * bv_sec_read, bv_mirror_status_read, bv_status_stale).
 *   vstatus --params FILE [--mirror-max-age-ms N]   (default N 150: functions.mirror_ctl.max_age_ms)
 * Prints one key=value line per section (plant, lka, act, mirror). Exit 0; 2 usage/params; 4 region absent/invalid. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../common/bv_gw.h"
#include "../common/bv_mode.h"
#include "../common/bv_qnx.h"
#include "../common/bv_status.h"

static const char *rcname(int rc) { return rc == BV_READ_OK ? "OK" : rc == BV_READ_INVALID ? "INVALID" : "UNAVAILABLE"; }
static const char *msname(int64_t s) { return s == BV_MS_STARTING ? "STARTING" : s == BV_MS_RUNNING ? "RUNNING" : s == BV_MS_DONE ? "DONE" : "?"; }

int main(int argc, char **argv) {
    int64_t max_age_ms = 150;
    if (!(argc == 3 || argc == 5) || strcmp(argv[1], "--params") || (argc == 5 && strcmp(argv[3], "--mirror-max-age-ms"))) {
        fprintf(stderr, "usage: vstatus --params FILE [--mirror-max-age-ms N]\n");
        return 2;
    }
    if (argc == 5) { char *e; max_age_ms = strtoll(argv[4], &e, 10); if (*e || max_age_ms < 1) { fprintf(stderr, "vstatus: bad max age\n"); return 2; } }
    bv_params P;
    char sha[80], err[256];
    if (bvq_load_params(argv[2], &P, sha, err, sizeof err)) { fprintf(stderr, "vstatus: params: %s\n", err); return 2; }
    int fd = shm_open(BV_SHM_NAME, O_RDONLY, 0);
    if (fd < 0) { printf("vstatus: region %s absent\n", BV_SHM_NAME); return 4; }
    struct stat st;
    if (fstat(fd, &st) < 0 || st.st_size != (off_t)sizeof(bv_region)) { printf("vstatus: region size %lld != %zu\n", (long long)st.st_size, sizeof(bv_region)); close(fd); return 4; }
    const bv_region *R = mmap(NULL, sizeof(bv_region), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (R == MAP_FAILED) { printf("vstatus: mmap PROT_READ failed\n"); return 4; }
    int vrc = bv_region_validate(R, sizeof(bv_region), (uint32_t)P.ring_capacity);
    if (vrc != BV_REGION_OK) { printf("vstatus: region invalid: %s\n", bv_region_err(vrc)); return 4; }
    bv_plant_state ps; bv_lka_status ls; bv_act_state as; bv_mirror_status ms; uint64_t g = 0;
    int rc = bv_sec_read(&R->plant, &ps, sizeof ps, BV_SEQ_RETRIES, &g);
    if (rc == BV_READ_OK) printf("plant: rc=OK gen=%llu alive=%u mode=%s mode_seq=%lld v=%.6f plant_ts_us=%lld\n", (unsigned long long)g, bv_sec_alive(&R->plant),
                                 bv_mode_name(ps.mode), (long long)ps.mode_seq, ps.v, (long long)ps.plant_ts_us);
    else printf("plant: rc=%s\n", rcname(rc));
    rc = bv_sec_read(&R->lka, &ls, sizeof ls, BV_SEQ_RETRIES, &g);
    if (rc == BV_READ_OK) printf("lka: rc=OK gen=%llu alive=%u heartbeat=%lld cycle=%lld done=%lld\n", (unsigned long long)g, bv_sec_alive(&R->lka),
                                 (long long)ls.heartbeat, (long long)ls.cycle, (long long)ls.done);
    else printf("lka: rc=%s\n", rcname(rc));
    rc = bv_sec_read(&R->act, &as, sizeof as, BV_SEQ_RETRIES, &g);
    if (rc == BV_READ_OK) printf("act: rc=OK gen=%llu alive=%u fn_state=%s last_cycle=%lld applied_delta=%.6f\n", (unsigned long long)g, bv_sec_alive(&R->act),
                                 bv_state_name((int)as.fn_state), (long long)as.last_cycle, as.applied_delta);
    else printf("act: rc=%s\n", rcname(rc));
    rc = bv_mirror_status_read(R, &ms, &g);
    int64_t now = bvq_now_us(); /* after the status read, so the age is never negative for a current stamp */
    if (rc == BV_READ_OK)
        printf("mirror: rc=OK gen=%llu alive=%u state=%s heartbeat=%lld cycle=%lld release_us=%lld completion_us=%lld response_us=%lld late_total=%lld "
               "warn_total=%lld now_us=%lld age_us=%lld max_age_us=%lld stale=%d\n",
               (unsigned long long)g, bv_sec_alive(&R->mirror), msname(ms.state), (long long)ms.heartbeat, (long long)ms.cycle, (long long)ms.release_us,
               (long long)ms.completion_us, (long long)ms.response_us, (long long)ms.late_total, (long long)ms.warn_total, (long long)now,
               (long long)bv_status_age_us(now, ms.completion_us), (long long)(max_age_ms * 1000), bv_status_stale(now, ms.completion_us, max_age_ms * 1000));
    else printf("mirror: rc=%s now_us=%lld stale=1\n", rcname(rc), (long long)now);
    munmap((void *)R, sizeof(bv_region));
    return 0;
}
