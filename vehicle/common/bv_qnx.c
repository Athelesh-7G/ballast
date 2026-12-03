#define _QNX_SOURCE
#include "bv_qnx.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <sys/syspage.h>
#include <time.h>
#include <unistd.h>

#include "bv_rec.h"

int64_t bvq_now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

int bvq_sleep_until_us(int64_t t_us, volatile int *stop) {
    /* designated initializers: QNX declares fields in an order a positional initializer gets wrong
     * (PLATFORM_FACTS A8 itimerspec row) */
    struct timespec ts = {.tv_sec = t_us / 1000000, .tv_nsec = (t_us % 1000000) * 1000};
    for (;;) {
        int rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
        if (rc == 0) return 0;
        if (rc != EINTR) return rc;
        if (stop && *stop) return EINTR;
    }
}

int bvq_place(int cpu, int prio, char *msg, size_t n) {
    unsigned buf[1 + 2 * 8];
    int rs = RMSK_SIZE(_syspage_ptr->num_cpu);
    if (rs > 8) rs = 8;
    memset(buf, 0, sizeof buf);
    buf[0] = (unsigned)rs;
    buf[1] = 1u << cpu;
    buf[1 + rs] = 1u << cpu;
    int rc1 = ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf);
    int e1 = errno;
    memset(buf, 0, sizeof buf); /* zero masks: get only (PLATFORM_FACTS A6/A7) */
    buf[0] = (unsigned)rs;
    ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf);
    unsigned run = buf[1], inh = buf[1 + rs];
    struct sched_param sp = {.sched_priority = prio};
    int rc2 = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    int pol = -1;
    struct sched_param gp;
    pthread_getschedparam(pthread_self(), &pol, &gp);
    int ok = rc1 == 0 && rc2 == 0 && run == (1u << cpu) && inh == (1u << cpu) && pol == SCHED_FIFO && gp.sched_priority == prio;
    snprintf(msg, n, "uid=%d cpu=%d prio=%d runmask_set=%d(%s) run=0x%x inherit=0x%x setsched=%d(%s) policy=%s prio=%d -> %s", (int)getuid(), cpu,
             prio, rc1, rc1 ? strerror(e1) : "EOK", run, inh, rc2, rc2 ? strerror(rc2) : "EOK", pol == SCHED_FIFO ? "FIFO" : "OTHER",
             gp.sched_priority, ok ? "OK" : "MISMATCH");
    return ok ? 0 : -1;
}

int bvq_load_params(const char *path, bv_params *p, char *sha, char *err, size_t errn) {
    static char text[16384];
    int fd = open(path, O_RDONLY);
    if (fd < 0) { snprintf(err, errn, "open %s: %s", path, strerror(errno)); return -1; }
    ssize_t n = read(fd, text, sizeof text - 1);
    close(fd);
    if (n <= 0 || n >= (ssize_t)sizeof text - 1) { snprintf(err, errn, "read %s: bad size", path); return -1; }
    text[n] = 0;
    strcpy(sha, "unknown");
    const char *k = strstr(text, "# config_sha256=");
    if (k) { k += 16; size_t i = 0; while (i < 64 && k[i] && k[i] != '\n') { sha[i] = k[i]; i++; } sha[i] = 0; }
    return bv_params_parse(text, (size_t)n, p, err, errn);
}

int bvq_region_create(bv_region **out, uint32_t ring_capacity, char *err, size_t errn) {
    int fd = shm_open(BV_SHM_NAME, O_RDWR | O_CREAT | O_EXCL, 0660);
    if (fd < 0) {
        snprintf(err, errn, "shm_open(%s, O_CREAT|O_EXCL): %s%s", BV_SHM_NAME, strerror(errno),
                 errno == EEXIST ? " (stale region: refused; the run script removes it at the end of a run or with --clean)" : "");
        return -1;
    }
    fchmod(fd, 0660);
    if (ftruncate(fd, (off_t)sizeof(bv_region)) < 0) { snprintf(err, errn, "ftruncate: %s", strerror(errno)); close(fd); return -1; }
    void *m = mmap(NULL, sizeof(bv_region), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) { snprintf(err, errn, "mmap: %s", strerror(errno)); return -1; }
    int rc = bv_region_init(m, sizeof(bv_region), ring_capacity, (uint32_t)getuid());
    if (rc) { snprintf(err, errn, "region init: %s", bv_region_err(rc)); return -1; }
    *out = m;
    return 0;
}

static int64_t clk(void *c) { (void)c; return bvq_now_us(); }
static void pause_1ms(void *c) { (void)c; struct timespec d = {.tv_sec = 0, .tv_nsec = 1000000}; nanosleep(&d, NULL); }

/* A8c: shm effects for bv_region_attach_wait (vehicle/common/bv_shm.c); the wait logic itself is pure and host-tested. */
static int q_open(void *c) { (void)c; int fd = shm_open(BV_SHM_NAME, O_RDWR, 0); return fd < 0 ? -errno : fd; }
static int64_t q_size(void *c, int h) { (void)c; struct stat st; return fstat(h, &st) < 0 ? -1 : (int64_t)st.st_size; }
static void *q_map(void *c, int h) {
    (void)c;
    void *m = mmap(NULL, sizeof(bv_region), PROT_READ | PROT_WRITE, MAP_SHARED, h, 0);
    return m == MAP_FAILED ? NULL : m;
}
static void q_close(void *c, int h) { (void)c; close(h); }
static void q_unmap(void *c, void *m) { (void)c; munmap(m, sizeof(bv_region)); }

int bvq_region_attach(bv_region **out, uint32_t ring_capacity, int64_t timeout_us, char *err, size_t errn) {
    static const bv_attach_ops ops = {q_open, q_size, q_map, q_close, q_unmap, clk, pause_1ms};
    bv_attach_diag d;
    int rc = bv_region_attach_wait(&ops, NULL, ring_capacity, timeout_us, out, &d);
    if (rc) {
        snprintf(err, errn, "region %s: %s (code %d, timeout %lld us, last size %lld, expected %zu, last errno %s)", BV_SHM_NAME,
                 bv_attach_err(rc), rc, (long long)timeout_us, (long long)d.last_size, sizeof(bv_region),
                 d.last_errno ? strerror(d.last_errno) : "none");
        return -1;
    }
    return 0;
}

void bvq_region_unmap(bv_region *r) { if (r) munmap(r, sizeof(bv_region)); }

void bvq_boot_id(char out[40]) {
    char b[64];
    int fd = open("/dev/shmem/ballast_boot_id", O_RDONLY);
    ssize_t n = fd < 0 ? -1 : read(fd, b, sizeof b);
    if (fd >= 0) close(fd);
    bv_boot_id_from(b, n < 0 ? 0 : (size_t)n, out);
}

int bvq_lock_memory(void) { return mlockall(MCL_CURRENT | MCL_FUTURE) ? errno : 0; }

void bvq_pretouch(void *p, size_t n) {
    volatile char *c = p;
    for (size_t i = 0; i < n; i += 4096) c[i] = 0;
    if (n) c[n - 1] = 0;
}

int bvq_write_excl(const char *path, const char *buf, size_t n) {
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0640);
    if (fd < 0) return errno;
    size_t off = 0;
    while (off < n) {
        ssize_t w = write(fd, buf + off, n - off);
        if (w <= 0) { int e = errno; close(fd); return e ? e : EIO; }
        off += (size_t)w;
    }
    return close(fd) ? errno : 0;
}

static volatile int *g_stop;
static void on_signal(int s) { (void)s; if (g_stop) *g_stop = 1; }
void bvq_install_stop_handler(volatile int *stop) {
    g_stop = stop;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
}

uint64_t bvq_cycles(void) { return ClockCycles(); }
uint64_t bvq_cycles_per_sec(void) { return SYSPAGE_ENTRY(qtime)->cycles_per_sec; }
