/* bv_tring_qnx: QNX adapter of the P-A10-1 telemetry ring (startup only: create/map for the producer, open read-only for
 * ballast-telemetry). Kept apart from bv_qnx.c so the diagnostic builds that link bv_qnx.c are unaffected. */
#define _QNX_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "bv_qnx.h"
#include "bv_tring.h"
int bvq_tring_create(const char *shm_name, uint32_t capacity, uint32_t src, uint32_t tele_on, const char *boot_id, const char *run_id,
                     struct bv_tring_s **out, char *err, size_t errn) {
    size_t bytes = bv_tring_bytes(capacity);
    int fd = shm_open(shm_name, O_RDWR | O_CREAT | O_EXCL, 0644);
    if (fd < 0) {
        snprintf(err, errn, "shm_open(%s, O_CREAT|O_EXCL): %s%s", shm_name, strerror(errno),
                 errno == EEXIST ? " (stale telemetry ring: refused; the run script removes it)" : "");
        return -1;
    }
    fchmod(fd, 0644);
    if (ftruncate(fd, (off_t)bytes) < 0) { snprintf(err, errn, "ftruncate %s: %s", shm_name, strerror(errno)); close(fd); return -1; }
    void *m = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) { snprintf(err, errn, "mmap %s: %s", shm_name, strerror(errno)); return -1; }
    bvq_pretouch(m, bytes); /* writes one byte per page: must come BEFORE the initialisation */
    if (bv_tring_init(m, bytes, capacity, src, tele_on, boot_id, run_id)) { snprintf(err, errn, "tring init %s: bad capacity %u", shm_name, capacity); return -1; }
    *out = m;
    return 0;
}

int bvq_tring_open_ro(const char *shm_name, const struct bv_tring_s **out, size_t *bytes, char *err, size_t errn) {
    int fd = shm_open(shm_name, O_RDONLY, 0);
    if (fd < 0) { snprintf(err, errn, "shm_open(%s, O_RDONLY): %s", shm_name, strerror(errno)); return -1; }
    struct stat st;
    if (fstat(fd, &st) < 0 || st.st_size < (off_t)sizeof(bv_tring)) { snprintf(err, errn, "%s: size not ready", shm_name); close(fd); return -1; }
    void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) { snprintf(err, errn, "mmap PROT_READ %s: %s", shm_name, strerror(errno)); return -1; }
    int rc = bv_tring_check(m, (size_t)st.st_size);
    if (rc) { snprintf(err, errn, "%s: header check %d", shm_name, rc); munmap(m, (size_t)st.st_size); return -1; }
    *out = m; *bytes = (size_t)st.st_size;
    return 0;
}
