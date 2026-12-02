/* ham_probe: HAM restart probe for Ballast step A ("HAM restarts a killed test process").
 *
 *   ham_probe victim  --log PATH [--bootid PATH]
 *   ham_probe run     --entity NAME --cmd "VICTIM COMMAND LINE" --log PATH --n N [--bootid PATH]
 *   ham_probe cleanup --entity NAME [--log PATH]
 *
 * victim:  appends "pid boot_id ts_monotonic_us\n" to --log (boot ID from --bootid,
 *          default /dev/shmem/ballast_boot_id, or "MISSING"), then sleeps forever.
 * run:     ONE process owns the whole HAM lifecycle: ham_connect, ham_attach(pid -1, cmd)
 *          so HAM starts the victim, CONDDEATH condition + restart action (both
 *          HREARMAFTERRESTART, otherwise HAM prunes them after the first restart), N
 *          kill/restart trials, then ham_detach + kill of the last victim + ham_disconnect
 *          on EVERY exit path (normal, error, SIGINT/SIGTERM). Prints a CSV; exit 0 only if
 *          every HAM call and every trial succeeded.
 * cleanup: recovery for a leftover entity: ham_detach_name (documented lookup by name),
 *          then, if --log is given, kill the last logged victim after the identity check.
 *
 * Kill guard: a pid is killed only if it is alive, is not this process, its
 * /proc/<pid>/exefile equals the victim executable (first token of --cmd, or this
 * binary's own path for cleanup) and argv[1] in /proc/<pid>/cmdline is "victim".
 * Latency = victim's own start timestamp - t0 taken just before SIGKILL; both are
 * CLOCK_MONOTONIC on the same guest. Informal E-Q sample only; this is not R4.
 */
#define _POSIX_C_SOURCE 200809L
#define _QNX_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <ha/ham.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_BOOTID "/dev/shmem/ballast_boot_id"
#define WAIT_MS 5000
#define POLL_NS 1000000L /* 1 ms */

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int s) { (void)s; g_stop = 1; }

static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static void sleep_ns(long ns)
{
    struct timespec t = {0, ns};
    nanosleep(&t, NULL);
}

static void read_bootid(const char *path, char out[33])
{
    strcpy(out, "MISSING");
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    char b[34];
    ssize_t n = read(fd, b, sizeof b);
    close(fd);
    if (n != 33 || b[32] != '\n') return;
    for (int i = 0; i < 32; i++) {
        if (!((b[i] >= '0' && b[i] <= '9') || (b[i] >= 'a' && b[i] <= 'f'))) return;
    }
    memcpy(out, b, 32);
    out[32] = '\0';
}

/* ---- victim ---- */
static int do_victim(const char *log, const char *bootid)
{
    char id[33];
    read_bootid(bootid, id);
    /* A7 S4: the victim's own runmask and inherit mask, read twice with the get-only form
     * (ThreadCtl _NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, both masks 0 = "left unaltered").
     * Appended after the three fields that last_rec() parses, so the run loop is unaffected. */
    unsigned m1[1 + 2 * 4], m2[1 + 2 * 4];
    int rs = RMSK_SIZE(_syspage_ptr->num_cpu);
    int rc1 = -1, rc2 = -1, e1 = E2BIG, e2 = E2BIG;
    memset(m1, 0, sizeof m1);
    memset(m2, 0, sizeof m2);
    if (rs <= 4) {
        m1[0] = m2[0] = (unsigned)rs;
        rc1 = ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, m1);
        e1 = rc1 == -1 ? errno : 0;
        rc2 = ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, m2);
        e2 = rc2 == -1 ? errno : 0;
    }
    char line[256];
    int len = snprintf(line, sizeof line, "%d %s %lld rc1=%d:%d runmask1=0x%x inherit1=0x%x rc2=%d:%d runmask2=0x%x inherit2=0x%x ppid=%d\n",
                       (int)getpid(), id, (long long)now_us(), rc1, e1, m1[1], m1[1 + rs], rc2, e2, m2[1], m2[1 + rs], (int)getppid());
    int fd = open(log, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0 || write(fd, line, (size_t)len) != len) {
        fprintf(stderr, "ham_probe victim: cannot append to %s: %s\n", log, strerror(errno));
        return 1;
    }
    close(fd);
    for (;;) pause();
}

/* ---- log parsing ---- */
struct rec { int pid; char id[33]; long long ts; int count; };

/* Parses the last complete line; count = number of complete lines. 0 ok, -1 none. */
static int last_rec(const char *log, struct rec *r)
{
    int fd = open(log, O_RDONLY);
    if (fd < 0) return -1;
    static char buf[65536];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';
    int count = 0;
    char *last = NULL;
    for (char *p = buf; *p; ) {
        char *nl = strchr(p, '\n');
        if (!nl) break; /* ignore an incomplete tail */
        count++;
        last = p;
        p = nl + 1;
    }
    if (!last) return -1;
    if (sscanf(last, "%d %32s %lld", &r->pid, r->id, &r->ts) != 3) return -1;
    r->count = count;
    return 0;
}

/* ---- kill guard ---- */
static int read_file(const char *path, char *buf, size_t cap, size_t *len)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, cap - 1);
    close(fd);
    if (n < 0) return -1;
    buf[n] = '\0';
    *len = (size_t)n;
    return 0;
}

static int is_our_victim(int pid, const char *exe, char *why, size_t whylen)
{
    char path[64], buf[1024];
    size_t len;
    if (pid <= 1 || pid == (int)getpid()) { snprintf(why, whylen, "pid %d is self/invalid", pid); return 0; }
    if (kill(pid, 0) != 0) { snprintf(why, whylen, "pid %d not alive: %s", pid, strerror(errno)); return 0; }
    snprintf(path, sizeof path, "/proc/%d/exefile", pid);
    if (read_file(path, buf, sizeof buf, &len) != 0) { snprintf(why, whylen, "cannot read %s", path); return 0; }
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\0')) buf[--len] = '\0';
    if (strcmp(buf, exe) != 0) { snprintf(why, whylen, "pid %d exefile '%s' != '%s'", pid, buf, exe); return 0; }
    snprintf(path, sizeof path, "/proc/%d/cmdline", pid);
    if (read_file(path, buf, sizeof buf, &len) != 0) { snprintf(why, whylen, "cannot read %s", path); return 0; }
    size_t a0 = strnlen(buf, len); /* argv[0] ends at the first NUL */
    if (a0 + 1 >= len || strcmp(buf + a0 + 1, "victim") != 0) {
        snprintf(why, whylen, "pid %d argv[1] is not 'victim'", pid);
        return 0;
    }
    return 1;
}

static void first_token(const char *cmd, char *out, size_t cap)
{
    size_t i = 0;
    while (cmd[i] == ' ') cmd++;
    while (cmd[i] && cmd[i] != ' ' && i + 1 < cap) { out[i] = cmd[i]; i++; }
    out[i] = '\0';
}

/* Kill a verified victim and wait (bounded) until it is gone. 0 ok/absent, -1 refused/failed. */
static int kill_victim(int pid, const char *exe)
{
    char why[256];
    if (kill(pid, 0) != 0) return 0; /* already gone */
    if (!is_our_victim(pid, exe, why, sizeof why)) {
        fprintf(stderr, "ham_probe: NOT killing: %s\n", why);
        return -1;
    }
    kill(pid, SIGKILL);
    for (int i = 0; i < WAIT_MS; i++) {
        if (kill(pid, 0) != 0) return 0;
        sleep_ns(POLL_NS);
    }
    fprintf(stderr, "ham_probe: pid %d still alive after SIGKILL\n", pid);
    return -1;
}

/* ---- run ---- */
static int do_run(const char *ent, const char *cmd, const char *log, int n, const char *bootid)
{
    (void)bootid;
    char exe[512];
    first_token(cmd, exe, sizeof exe);
    int ok = 1, connected = 0;
    ham_entity_t *eh = NULL;
    ham_condition_t *ch = NULL;
    ham_action_t *ah = NULL;
    struct rec first = {0}, cur = {0}, nxt = {0};
    long long *lat = calloc((size_t)n, sizeof *lat);
    int *oldp = calloc((size_t)n, sizeof *oldp), *newp = calloc((size_t)n, sizeof *newp);
    int *same = calloc((size_t)n, sizeof *same);
    int done = 0;

    if (!lat || !oldp || !newp || !same) { fprintf(stderr, "ham_probe: out of memory\n"); return 1; }
    unlink(log); /* fresh log for this run (the path is given by the caller) */

    if (ham_connect(0) != 0) { fprintf(stderr, "ham_probe: ham_connect: %s\n", strerror(errno)); ok = 0; goto out; }
    connected = 1;
    eh = ham_attach(ent, 0, -1, cmd, 0);
    if (!eh) { fprintf(stderr, "ham_probe: ham_attach(%s): %s\n", ent, strerror(errno)); ok = 0; goto out; }
    ch = ham_condition(eh, CONDDEATH, "death", HREARMAFTERRESTART);
    if (!ch) { fprintf(stderr, "ham_probe: ham_condition: %s\n", strerror(errno)); ok = 0; goto out; }
    ah = ham_action_restart(ch, "restart", cmd, HREARMAFTERRESTART);
    if (!ah) { fprintf(stderr, "ham_probe: ham_action_restart: %s\n", strerror(errno)); ok = 0; goto out; }

    int64_t dl = now_us() + (int64_t)WAIT_MS * 1000;
    while (last_rec(log, &first) != 0) {
        if (g_stop || now_us() > dl) { fprintf(stderr, "ham_probe: no first victim line within %d ms\n", WAIT_MS); ok = 0; goto out; }
        sleep_ns(POLL_NS);
    }

    for (int t = 0; t < n && !g_stop; t++) {
        char why[256];
        if (last_rec(log, &cur) != 0) { fprintf(stderr, "ham_probe: trial %d: cannot read log\n", t + 1); ok = 0; break; }
        if (!is_our_victim(cur.pid, exe, why, sizeof why)) {
            fprintf(stderr, "ham_probe: trial %d aborted, not killing: %s\n", t + 1, why);
            ok = 0;
            break;
        }
        int64_t t0 = now_us();
        if (kill(cur.pid, SIGKILL) != 0) { fprintf(stderr, "ham_probe: kill: %s\n", strerror(errno)); ok = 0; break; }
        int got = 0;
        dl = t0 + (int64_t)WAIT_MS * 1000;
        while (!g_stop && now_us() <= dl) {
            if (last_rec(log, &nxt) == 0 && nxt.count > cur.count && nxt.pid != cur.pid) { got = 1; break; }
            sleep_ns(POLL_NS);
        }
        if (!got) { fprintf(stderr, "ham_probe: trial %d: no restart within %d ms\n", t + 1, WAIT_MS); ok = 0; break; }
        oldp[t] = cur.pid;
        newp[t] = nxt.pid;
        lat[t] = nxt.ts - (long long)t0;
        same[t] = (strcmp(nxt.id, first.id) == 0 && strcmp(first.id, "MISSING") != 0);
        if (!same[t]) ok = 0;
        done++;
    }
    if (g_stop) { fprintf(stderr, "ham_probe: interrupted by signal\n"); ok = 0; }

out:
    /* Cleanup on every path: detach first (HAM must not restart), then kill the victim. */
    if (eh) {
        if (ham_detach(eh, 0) != 0) { fprintf(stderr, "ham_probe: ham_detach: %s\n", strerror(errno)); ok = 0; }
    }
    if (ah) ham_action_handle_free(ah);
    if (ch) ham_condition_handle_free(ch);
    if (eh) ham_entity_handle_free(eh);
    if (eh) { /* victim left running after detach? kill it (guarded) */
        struct rec r;
        sleep_ns(200 * POLL_NS); /* let any in-flight restart finish logging */
        if (last_rec(log, &r) == 0 && kill_victim(r.pid, exe) != 0) ok = 0;
    }
    if (connected && ham_disconnect(0) != 0) { fprintf(stderr, "ham_probe: ham_disconnect: %s\n", strerror(errno)); ok = 0; }

    printf("trial,old_pid,new_pid,restart_latency_us,boot_id,boot_id_same\n");
    for (int t = 0; t < done; t++) {
        printf("%d,%d,%d,%lld,%s,%s\n", t + 1, oldp[t], newp[t], lat[t], first.id, same[t] ? "yes" : "NO");
    }
    printf("# trials_completed=%d of %d; result=%s\n", done, n, (ok && done == n) ? "OK" : "FAIL");
    free(lat); free(oldp); free(newp); free(same);
    return (ok && done == n) ? 0 : 1;
}

/* ---- cleanup ---- */
static int do_cleanup(const char *ent, const char *log, const char *self)
{
    int rc = 0;
    if (ham_detach_name(0, ent, 0) == 0) {
        printf("cleanup: entity '%s' detached\n", ent);
    } else if (errno == ENOENT) {
        printf("cleanup: no entity '%s'\n", ent);
    } else {
        fprintf(stderr, "cleanup: ham_detach_name(%s): %s\n", ent, strerror(errno));
        rc = 1;
    }
    if (log) {
        struct rec r;
        if (last_rec(log, &r) == 0) {
            if (kill_victim(r.pid, self) != 0) rc = 1;
            else printf("cleanup: last logged victim pid %d not running now\n", r.pid);
        }
    }
    return rc;
}

static int usage(void)
{
    fprintf(stderr,
            "usage: ham_probe victim --log PATH [--bootid PATH]\n"
            "       ham_probe run --entity NAME --cmd \"CMDLINE\" --log PATH --n N [--bootid PATH]\n"
            "       ham_probe cleanup --entity NAME [--log PATH]\n");
    return 2;
}

int main(int argc, char **argv)
{
    if (argc < 2) return usage();
    const char *mode = argv[1], *log = NULL, *ent = NULL, *cmd = NULL, *bootid = DEFAULT_BOOTID;
    long n = -1;
    for (int i = 2; i < argc; i++) {
        if (i + 1 >= argc || argv[i + 1][0] == '\0') return usage();
        if (strcmp(argv[i], "--log") == 0) log = argv[++i];
        else if (strcmp(argv[i], "--entity") == 0) ent = argv[++i];
        else if (strcmp(argv[i], "--cmd") == 0) cmd = argv[++i];
        else if (strcmp(argv[i], "--bootid") == 0) bootid = argv[++i];
        else if (strcmp(argv[i], "--n") == 0) {
            char *e;
            n = strtol(argv[++i], &e, 10);
            if (*e || n < 1 || n > 1000) return usage();
        } else return usage();
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if (strcmp(mode, "victim") == 0) {
        if (!log || ent || cmd || n != -1) return usage();
        return do_victim(log, bootid);
    }
    if (strcmp(mode, "run") == 0) {
        if (!log || !ent || !cmd || n < 1 || cmd[0] != '/') return usage();
        return do_run(ent, cmd, log, (int)n, bootid);
    }
    if (strcmp(mode, "cleanup") == 0) {
        if (!ent || cmd || n != -1) return usage();
        char self[512];
        size_t len;
        char path[64];
        snprintf(path, sizeof path, "/proc/%d/exefile", (int)getpid());
        if (read_file(path, self, sizeof self, &len) != 0) return 1;
        while (len > 0 && (self[len - 1] == '\n' || self[len - 1] == '\0')) self[--len] = '\0';
        return do_cleanup(ent, log, self);
    }
    return usage();
}
