/* supervisor/ballastd.c: the Ballast live supervisor on QNX 8.0.5 (PROMPT 28, plan §5, §6, §7.2-§7.4, §13 step D).
 *
 * The thinnest adapter shell around the unchanged pure core (core/), the manifest parser and the journal codec
 * (parse/). It owns the clock (CLOCK_MONOTONIC), turns observations into core events, and turns core actions into
 * effects:
 *   CHECK         the adapter computes the package SHA-256, reads the previous container's image tag and compares the
 *                 target identity, then delivers CHECK (the core decides).
 *   import        qcmctl image list: the locked image ref must be present (images are imported beforehand by
 *                 scripts/import-images.sh; this build verifies, it does not re-import).
 *   stage/start   qcmctl container create -I <json> / qcmctl container start <name> (helper, low priority).
 *   contain       in-process SchedSet of every candidate thread to priority 1 (PROCMGR_AID_SCHEDULE).
 *   stop_graceful qcmctl container stop (helper); stop_forced: in-process kill(SIGKILL) (PROCMGR_AID_SIGNAL).
 *   route_switch, route_restore, remove_previous: SIMULATED (no proxy in this build); logged as "simulated".
 * Evidence: lka_steer per-cycle verdicts from the actuator_gw telemetry ring (/dev/shmem/ballast_tele_gw, read-only,
 * private cursor) on the 5 ms tick, as a window of the last budget_samples cycles; vehicle mode from the plant ring;
 * candidate ready / alive / priority from an evidence thread at low priority (HTTP /health, kill(pid,0), /proc).
 * Journal: /data, write + fsync after the effects of the same step (safety actions never wait for /data).
 * Recovery: when the journal already holds a transaction without a terminal record, the process is a restart (HAM):
 * it reads the journal, builds the recovery input (J-28) and runs core_recover, then continues the same loop.
 * Output: an event log (key=value lines, mono_us on CLOCK_MONOTONIC, the clock of the harness CSVs) and the core's
 * canonical trace.
 * /dev/ballast (PROMPT 30, E1; supervisor/ballast_rm.c): a read-only resource manager thread (status, journal tail,
 * events) at low priority; the main thread publishes to it with a try-lock once per tick and never blocks on it.
 * Opt-in with --resmgr (off by default). */
#define _QNX_SOURCE
#include <arpa/inet.h>
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/procfs.h>
#include <sys/procmgr.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "ballast_core.h"
#include "ballast_journal.h"
#include "ballast_manifest.h"
#include "ballast_rm.h"
#include "sim.h"
#include "../vehicle/common/bv_tring.h"
#include "../vehicle/common/bv_qnx.h"

#define TICK_US 5000
#define WARN_US 3100      /* frozen A13 warn threshold (results/qnx/a13-pilot.md) */
#define DEADLINE_US 5000
#define WIN_N 100u        /* lka_steer window: the last 100 cycles (budget_samples) */
#define MAXT 64
#define MAXQ 256
#define MAXCH 8
#define JBUF (1u << 20)
#define TRACE_CAP (4u << 20)
#define TXID 7u

/* ---------------------------------------------------------------- options */
static const char *O_RUN, *O_POLICY = "ballast", *O_MANIFEST, *O_PKG, *O_CAND, *O_CAND_JSON, *O_PREV, *O_JOURNAL,
                  *O_HELPER = "/tmp/ballast_dlive/ballast-eff.sh", *O_ECU = "dc-sim-01", *O_ARCH = "x86_64",
                  *O_QNX = "8.0.5", *O_BASELINE = "ballast-ref-1";
static long O_OBSERVE_S = 20, O_CPU = 2, O_PRIO = 70, O_MAX_S = 120;

/* ---------------------------------------------------------------- log */
static FILE *LOG;
static int64_t T0; /* CLOCK_MONOTONIC us at process start */
static pthread_t MAIN_T;
static int RM_ON;
static const char *O_PREV_ID = "";
static void lg(const char *type, const char *fmt, ...)
{
    int64_t m = bvq_now_us();
    char b[2048];
    va_list ap;
    int k = snprintf(b, sizeof b, "t_us=%" PRId64 " mono_us=%" PRId64 " ev=%s ", m - T0, m, type);
    va_start(ap, fmt);
    if (k > 0 && (size_t)k < sizeof b) vsnprintf(b + k, sizeof b - (size_t)k, fmt, ap);
    va_end(ap);
    fputs(b, LOG);
    fputc('\n', LOG);
    fflush(LOG);
    if (RM_ON && pthread_equal(pthread_self(), MAIN_T)) brm_event(b); /* main thread only: a private ring, no lock */
}

/* ---------------------------------------------------------------- core state */
static core_state_t ST;
static core_output_t OUT;
static core_config_t CFG;
static core_profile_t PROF[1];
static core_manifest_t MAN;
static mf_manifest_t MF;
static int MF_RC = -1;
static uint32_t POLICY;
static uint64_t STEPS;
static char *TRBUF;
static core_trace_t TR;
static FILE *TRF;
static size_t TR_FLUSHED;

/* event queue (FIFO) */
static core_event_t Q[MAXQ];
static unsigned QH, QN;
static void push(const core_event_t *e)
{
    if (QN == MAXQ) {
        lg("ERROR", "what=queue_overflow");
        return;
    }
    Q[(QH + QN++) % MAXQ] = *e;
}

/* ---------------------------------------------------------------- journal */
static int JFD = -1;
static j_writer_t JW;
static j_sync_t JS;
static uint8_t BOOT[J_BOOT_ID_LEN];
static char BOOT_STR[40];
static uint8_t JB[J_REC_MAX + 64];

static void boot_id(void)
{
    bvq_boot_id(BOOT_STR);
    memset(BOOT, 0, sizeof BOOT);
    for (unsigned i = 0; i < J_BOOT_ID_LEN && BOOT_STR[2 * i] && BOOT_STR[2 * i + 1]; i++) {
        unsigned v = 0;
        sscanf(BOOT_STR + 2 * i, "%2x", &v);
        BOOT[i] = (uint8_t)v;
    }
}

/* write the records of one output, then ONE fsync; JD/JF go to the queue */
static void journal_records(const core_output_t *o)
{
    uint32_t deliver = J_DELIVER_NONE, rec = 0;
    int any = 0;
    for (uint32_t i = 0; i < o->n_act; i++) {
        const core_action_t *a = &o->act[i];
        size_t len = 0;
        int ok;
        if (a->cls != CORE_ACT_J) continue;
        ok = j_writer_entry(&JW, &a->j, ST.state, BOOT, bvq_now_us(), JB, sizeof JB, &len) == J_OK && JFD >= 0 &&
             write(JFD, JB, len) == (ssize_t)len;
        if (j_sync_write(&JS, a->j.rec, ok, &deliver, &rec) == J_OK && deliver != J_DELIVER_NONE) {
            core_event_t e = {0};
            e.type = deliver == J_DELIVER_JD ? CORE_EV_JD : CORE_EV_JF;
            e.rec = rec;
            push(&e);
        }
        any = 1;
    }
    if (any && !JS.broken) {
        int64_t t0 = bvq_now_us();
        int ok = fsync(JFD) == 0;
        int64_t t1 = bvq_now_us();
        if (j_sync_fsync(&JS, ok, &deliver, &rec) == J_OK && deliver != J_DELIVER_NONE) {
            core_event_t e = {0};
            e.type = deliver == J_DELIVER_JD ? CORE_EV_JD : CORE_EV_JF;
            e.rec = rec;
            push(&e);
            lg("JOURNAL", "fsync=%s fsync_us=%" PRId64 " durable_rec=%u", ok ? "ok" : "FAILED", t1 - t0, rec);
        }
    }
}

/* ---------------------------------------------------------------- world: candidate and helper children */
static volatile pid_t CAND_PID = -1;
static char CAND_IP[64];
static uint32_t BACKEND = CORE_BACKEND_PREV; /* simulated route */
static int CAND_STARTED;

typedef struct {
    pid_t pid;
    uint32_t kind, aid, txid, used, check;
    char out[128];
    int64_t t_spawn;
} child_t;
static child_t CH[MAXCH];

static pid_t spawn_helper(const char *op, const char *a1, const char *a2, const char *outpath)
{
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    struct sched_param sp = {0};
    pid_t pid = -1;
    char *argv[] = {"/bin/sh", (char *)O_HELPER, (char *)op, (char *)(a1 ? a1 : ""), (char *)(a2 ? a2 : ""), NULL};
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, outpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    posix_spawnattr_init(&at);
    /* children never inherit FIFO 70: SCHED_OTHER priority 10 (they must not preempt actuator_gw on CPU 2) */
    sp.sched_priority = 10;
    posix_spawnattr_setschedpolicy(&at, SCHED_OTHER);
    posix_spawnattr_setschedparam(&at, &sp);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSCHEDULER);
    if (posix_spawn(&pid, "/bin/sh", &fa, &at, argv, environ) != 0) pid = -1;
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    return pid;
}

static int child_new(const char *op, const char *a1, const char *a2, uint32_t kind, uint32_t aid, uint32_t txid, int check)
{
    for (int i = 0; i < MAXCH; i++)
        if (!CH[i].used) {
            child_t *c = &CH[i];
            memset(c, 0, sizeof *c);
            snprintf(c->out, sizeof c->out, "/tmp/ballast_dlive/%s.%s.%u.out", O_RUN, op, aid);
            c->pid = spawn_helper(op, a1, a2, c->out);
            c->kind = kind;
            c->aid = aid;
            c->txid = txid;
            c->check = check;
            c->used = c->pid > 0;
            c->t_spawn = bvq_now_us();
            lg("HELPER", "op=%s aid=%u pid=%d", op, aid, (int)c->pid);
            return c->used ? 0 : -1;
        }
    return -1;
}

static int read_kv(const char *path, const char *key, char *val, size_t n)
{
    FILE *f = fopen(path, "r");
    char line[512];
    size_t kl = strlen(key);
    int found = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, key, kl) && line[kl] == '=') {
            snprintf(val, n, "%s", line + kl + 1);
            val[strcspn(val, "\r\n")] = 0;
            found = 1;
        }
    fclose(f);
    return found;
}

static int pid_alive(pid_t p)
{
    char path[64];
    procfs_info in;
    int fd, alive;
    if (p <= 0) return 0;
    if (kill(p, 0) == -1 && errno == ESRCH) return 0;
    snprintf(path, sizeof path, "/proc/%d/as", (int)p);
    fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    memset(&in, 0, sizeof in);
    alive = devctl(fd, DCMD_PROC_INFO, &in, sizeof in, NULL) == EOK && !(in.flags & _NTO_PF_ZOMBIE);
    close(fd);
    return alive;
}

/* thread list of pid; returns count, -errno on open failure */
static int threads(pid_t p, int *tids, int *prios)
{
    char path[64];
    int n = 0, fd;
    procfs_status s;
    snprintf(path, sizeof path, "/proc/%d/as", (int)p);
    fd = open(path, O_RDONLY);
    if (fd < 0) return -errno;
    for (int tid = 1; n < MAXT; tid = (int)s.tid + 1) {
        memset(&s, 0, sizeof s);
        s.tid = tid;
        if (devctl(fd, DCMD_PROC_TIDSTATUS, &s, sizeof s, NULL) != EOK) break;
        tids[n] = (int)s.tid;
        prios[n] = s.priority;
        n++;
    }
    close(fd);
    return n;
}

static void completion(uint32_t txid, uint32_t aid, uint32_t kind, uint32_t out, uint32_t running)
{
    core_event_t e = {0};
    e.type = CORE_EV_CMP;
    e.txid = txid;
    e.aid = aid;
    e.kind = kind;
    e.out = out;
    e.backend = BACKEND;
    e.running = running;
    e.mode = ST.mode_known ? ST.mode : CORE_MODE_DRIVE;
    e.mode_seq = ST.mode_seq;
    push(&e);
}

/* ---------------------------------------------------------------- evidence: telemetry rings */
static const bv_tring *GWR, *PLR;
static size_t GWB, PLB;
static bv_tcursor GWC, PLC;
static struct {
    int64_t ts, cycle, e2e;
    int late, warn;
} WIN[WIN_N];
static unsigned WIN_HEAD, WIN_FILL;
static uint64_t GW_ALL, GW_LATE, GW_WARN, GW_LATE_AFTER_START, GW_WARN_AFTER_START;
static int64_t LAST_GW_TS = -1, CAND_START_MONO = -1, CONTAIN_MONO = -1;
static int FIRST_WARN_LOGGED, FIRST_MISS_LOGGED;
static uint64_t LATE_BEFORE_DECISION, LATE_AFTER_CONTAIN, WARN_AFTER_CONTAIN, CYC_AFTER_CONTAIN;
static int DECIDED;
static const char *LAST_DEC = "-", *LAST_REASON = "-";
static int RECOVERED;
static int64_t PL_TS = -1;
static uint32_t PL_MODE = 0, PL_MODE_SEQ = 0;

static void rings_attach(void)
{
    char err[128];
    if (!GWR && bvq_tring_map_ro("/ballast_tele_gw", (const void **)&GWR, &GWB, err, sizeof err) == 0) {
        if (bv_tring_check(GWR, GWB)) {
            bvq_tring_unmap(GWR, GWB);
            GWR = NULL;
        } else {
            bv_tcursor_init_oldest(&GWC, GWR);
            GWC.next = atomic_load(&((bv_tring *)GWR)->head); /* only new verdicts */
            lg("EVIDENCE", "ring=gw attached run_id=%.48s", GWR->run_id);
        }
    }
    if (!PLR && bvq_tring_map_ro("/ballast_tele_plant", (const void **)&PLR, &PLB, err, sizeof err) == 0) {
        if (bv_tring_check(PLR, PLB)) {
            bvq_tring_unmap(PLR, PLB);
            PLR = NULL;
        } else {
            bv_tcursor_init_oldest(&PLC, PLR);
            PLC.next = atomic_load(&((bv_tring *)PLR)->head);
            lg("EVIDENCE", "ring=plant attached");
        }
    }
}

/* drain the gw ring; returns 1 if new verdicts arrived */
static int gw_poll(void)
{
    bv_tele_gw g;
    uint64_t idx;
    int any = 0;
    if (!GWR) return 0;
    while (bv_tring_read(GWR, &GWC, &g, sizeof g, &idx) == 1) {
        int warn = g.fresh && g.e2e_us > WARN_US, late = g.late != 0;
        unsigned k = WIN_HEAD;
        WIN[k].ts = g.ts_us;
        WIN[k].cycle = g.cycle;
        WIN[k].e2e = g.e2e_us;
        WIN[k].late = late;
        WIN[k].warn = warn;
        WIN_HEAD = (WIN_HEAD + 1) % WIN_N;
        if (WIN_FILL < WIN_N) WIN_FILL++;
        GW_ALL++;
        GW_LATE += (uint64_t)late;
        GW_WARN += (uint64_t)warn;
        if (CAND_START_MONO >= 0 && g.ts_us >= CAND_START_MONO) {
            GW_LATE_AFTER_START += (uint64_t)late;
            GW_WARN_AFTER_START += (uint64_t)warn;
            if (warn && !FIRST_WARN_LOGGED) {
                FIRST_WARN_LOGGED = 1;
                lg("FIRST_WARN", "cycle=%" PRId64 " e2e_us=%" PRId64 " gw_ts_us=%" PRId64, g.cycle, g.e2e_us, g.ts_us);
            }
            if (late && !FIRST_MISS_LOGGED) {
                FIRST_MISS_LOGGED = 1;
                lg("FIRST_MISS", "cycle=%" PRId64 " e2e_us=%" PRId64 " fresh=%d gw_ts_us=%" PRId64, g.cycle, g.e2e_us, g.fresh,
                   g.ts_us);
            }
            if (!DECIDED) LATE_BEFORE_DECISION += (uint64_t)late;
        }
        if (CONTAIN_MONO >= 0 && g.ts_us > CONTAIN_MONO) {
            CYC_AFTER_CONTAIN++;
            LATE_AFTER_CONTAIN += (uint64_t)late;
            WARN_AFTER_CONTAIN += (uint64_t)warn;
        }
        LAST_GW_TS = g.ts_us;
        any = 1;
    }
    return any;
}

static void plant_poll(void)
{
    bv_tele_plant p;
    uint64_t idx;
    if (!PLR) return;
    while (bv_tring_read(PLR, &PLC, &p, sizeof p, &idx) == 1) {
        uint32_t m = p.mode == 1 ? CORE_MODE_DRIVE : CORE_MODE_PARKED; /* BV_MODE_DRIVE = 1, BV_MODE_PARKED = 0 */
        if (m != PL_MODE) {
            PL_MODE = m;
            PL_MODE_SEQ++;
        }
        PL_TS = p.ts_us;
    }
}

/* ---------------------------------------------------------------- evidence: candidate thread (low priority) */
static pthread_mutex_t EM = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int64_t ts;
    uint32_t ready, alive, prio_a, prio_b;
    int valid;
    int http;
    char health[160];
} EVD;
static atomic_int STOP_EV;

static int http_health(const char *ip, int *code, char *body, size_t n)
{
    struct sockaddr_in sa;
    struct timeval tv = {0, 300000};
    char buf[2048];
    int s, got = 0, r;
    *code = 0;
    body[0] = 0;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(18080);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1 || connect(s, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(s);
        return -1;
    }
    static const char req[] = "GET /health HTTP/1.0\r\n\r\n";
    if (write(s, req, sizeof req - 1) != (ssize_t)(sizeof req - 1)) {
        close(s);
        return -1;
    }
    while (got < (int)sizeof buf - 1 && (r = (int)read(s, buf + got, sizeof buf - 1 - (size_t)got)) > 0) got += r;
    close(s);
    buf[got] = 0;
    if (sscanf(buf, "HTTP/%*s %d", code) != 1) return -1;
    {
        const char *p = strstr(buf, "\"period_us\":");
        snprintf(body, n, "%.40s", p ? p : "-");
    }
    return 0;
}

static void *ev_thread(void *arg)
{
    (void)arg;
    while (!atomic_load(&STOP_EV)) {
        pid_t p = CAND_PID;
        if (p > 0) {
            int tids[MAXT], prios[MAXT], code = 0, n, mx = 0;
            char body[160];
            int alive = pid_alive(p);
            int hr = CAND_IP[0] ? http_health(CAND_IP, &code, body, sizeof body) : -1;
            n = alive ? threads(p, tids, prios) : 0;
            for (int i = 0; i < n; i++)
                if (prios[i] > mx) mx = prios[i];
            pthread_mutex_lock(&EM);
            EVD.ts = bvq_now_us();
            EVD.alive = alive ? CORE_RUNNING : CORE_NOT_RUNNING;
            EVD.ready = hr == 0 ? (code == 200 ? CORE_READY : CORE_NOT_READY) : CORE_PROBE_TIMEOUT;
            EVD.prio_a = n > 0 ? CORE_OBSERVED : CORE_SIG_UNAVAILABLE;
            EVD.prio_b = n > 0 ? (uint32_t)mx : 0u;
            EVD.http = code;
            snprintf(EVD.health, sizeof EVD.health, "%s", hr == 0 ? body : "-");
            EVD.valid = 1;
            pthread_mutex_unlock(&EM);
        }
        struct timespec ts = {0, 100000000};
        nanosleep(&ts, NULL);
    }
    return NULL;
}

/* ---------------------------------------------------------------- effects */
static void do_contain(const core_eff_t *x)
{
    int tids[MAXT], prios[MAXT], n, bad = 0, err = 0;
    int64_t t0 = bvq_now_us(), t1;
    pid_t p = CAND_PID;
    n = p > 0 ? threads(p, tids, prios) : -ESRCH;
    for (int i = 0; i < n; i++) {
        struct sched_param sp = {0};
        sp.sched_priority = 1;
        if (SchedSet(p, tids[i], SCHED_NOCHANGE, &sp) == -1) err = errno;
    }
    for (int i = 0; i < n; i++) {
        struct sched_param sp = {0};
        if (SchedGet(p, tids[i], &sp) == -1 || sp.sched_priority != 1) bad++;
    }
    t1 = bvq_now_us();
    CONTAIN_MONO = t1;
    lg("CONTAIN", "aid=%u pid=%d threads=%d set_err=%d(%s) above_1=%d op_us=%" PRId64 " method=SchedSet_prio1", x->aid, (int)p, n,
       err, err ? strerror(err) : "EOK", bad, t1 - t0);
    completion(x->txid, x->aid, x->kind, n <= 0 ? 2u : err == EPERM ? 3u : err ? 2u : bad ? 4u : 1u, 0);
}

static void do_stop_forced(const core_eff_t *x)
{
    pid_t p = CAND_PID;
    int64_t t0 = bvq_now_us(), t1;
    int rc = p > 0 ? (kill(p, SIGKILL) == -1 ? errno : 0) : ESRCH;
    int alive = 1, lifted = 0;
    /* reap assist: a contained thread sits at priority 1 and can starve behind any FIFO 1 load on its CPU, so the
     * kernel never finishes its exit. With SIGKILL pending a thread runs no user code again; lifting the dying threads
     * to priority 10 (still below lka_steer's 60) lets the exit complete. */
    if (rc == 0) {
        int tids[MAXT], prios[MAXT];
        int n = threads(p, tids, prios);
        for (int i = 0; i < n; i++) {
            struct sched_param sp = {0};
            sp.sched_priority = 10;
            if (SchedSet(p, tids[i], SCHED_NOCHANGE, &sp) == 0) lifted++;
        }
    }
    for (int i = 0; i < 200 && (alive = pid_alive(p)); i++) {
        struct timespec ts = {0, 1000000};
        nanosleep(&ts, NULL);
    }
    t1 = bvq_now_us();
    lg("STOP", "mode=forced aid=%u pid=%d kill_rc=%d(%s) reap_assist_threads=%d running_after=%d op_us=%" PRId64, x->aid,
       (int)p, rc, rc ? strerror(rc) : "EOK", lifted, alive, t1 - t0);
    completion(x->txid, x->aid, x->kind, rc && rc != ESRCH ? 2u : 1u, (uint32_t)alive);
}

static void effect(const core_eff_t *x)
{
    char aid[16];
    snprintf(aid, sizeof aid, "%u", x->aid);
    switch (x->kind) {
    case CORE_K_IMPORT:
        lg("IMPORT", "aid=%u image_ref=%s method=verify_present", x->aid, MF.image_ref);
        if (child_new("import", MF.image_ref, NULL, x->kind, x->aid, x->txid, 0)) completion(x->txid, x->aid, x->kind, 2, 0);
        break;
    case CORE_K_STAGE:
        lg("STAGE", "aid=%u name=%s config=%s", x->aid, O_CAND, O_CAND_JSON);
        if (child_new("stage", O_CAND_JSON, O_CAND, x->kind, x->aid, x->txid, 0)) completion(x->txid, x->aid, x->kind, 2, 0);
        break;
    case CORE_K_START:
        lg("START", "aid=%u name=%s cpu_affinity=%u", x->aid, O_CAND, MF.cpu_affinity);
        CAND_START_MONO = bvq_now_us();
        if (child_new("start", O_CAND, NULL, x->kind, x->aid, x->txid, 0)) completion(x->txid, x->aid, x->kind, 2, 0);
        break;
    case CORE_K_ROUTE_SWITCH:
        BACKEND = CORE_BACKEND_CAND;
        lg("ROUTE", "aid=%u op=switch backend=CAND simulated=1 note=route_switch_simulated_no_proxy", x->aid);
        completion(x->txid, x->aid, x->kind, 1, (uint32_t)pid_alive(CAND_PID));
        break;
    case CORE_K_ROUTE_RESTORE:
        BACKEND = CORE_BACKEND_PREV;
        lg("ROUTE", "aid=%u op=restore backend=PREV simulated=1 note=route_switch_simulated_no_proxy", x->aid);
        completion(x->txid, x->aid, x->kind, 1, (uint32_t)pid_alive(CAND_PID));
        break;
    case CORE_K_REMOVE_PREVIOUS:
        lg("REMOVE_PREVIOUS", "aid=%u simulated=1 note=previous_kept_running prev=%s", x->aid, O_PREV);
        completion(x->txid, x->aid, x->kind, 1, (uint32_t)pid_alive(CAND_PID));
        break;
    case CORE_K_CONTAIN:
        do_contain(x);
        break;
    case CORE_K_STOP_GRACEFUL:
        lg("STOP", "mode=graceful aid=%u name=%s deadline_ms=%u", x->aid, O_CAND, CFG.stop_grace_ms);
        if (child_new("stop", O_CAND, NULL, x->kind, x->aid, x->txid, 0)) completion(x->txid, x->aid, x->kind, 2, 1);
        break;
    case CORE_K_STOP_FORCED:
        do_stop_forced(x);
        break;
    default:
        break;
    }
}

static void children_poll(void)
{
    for (int i = 0; i < MAXCH; i++) {
        child_t *c = &CH[i];
        int status = 0;
        pid_t r;
        if (!c->used) continue;
        r = waitpid(c->pid, &status, WNOHANG);
        if (r == 0) continue;
        c->used = 0;
        int ok = r == c->pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
        lg("HELPER_DONE", "aid=%u kind=%u exit=%d took_us=%" PRId64 " out=%s", c->aid, c->kind,
           WIFEXITED(status) ? WEXITSTATUS(status) : -1, bvq_now_us() - c->t_spawn, c->out);
        if (c->check) {
            char sha[100] = "", img[160] = "";
            core_event_t e = {0};
            read_kv(c->out, "pkg_sha256", sha, sizeof sha);
            read_kv(c->out, "prev_image", img, sizeof img);
            const char *tag = strrchr(img, ':');
            e.type = CORE_EV_CHECK;
            e.target_ok = !strcmp(MF.ecu_id, O_ECU) && !strcmp(MF.arch, O_ARCH) && !strcmp(MF.qnx, O_QNX) &&
                          !strcmp(MF.baseline, O_BASELINE);
            e.version_ok = tag && !strcmp(tag + 1, MF.running_version);
            e.digest_ok = ok && strlen(sha) == 64 && !strcmp(sha, MF.pkg_sha256);
            e.mode = PL_MODE ? PL_MODE : CORE_MODE_DRIVE;
            e.mode_seq = PL_MODE_SEQ;
            e.ts_us = PL_TS >= 0 ? PL_TS : bvq_now_us();
            lg("CHECK", "target_ok=%u version_ok=%u digest_ok=%u pkg_sha256=%s manifest_sha256=%s prev_image=%s running_version=%s",
               e.target_ok, e.version_ok, e.digest_ok, sha, MF.pkg_sha256, img, MF.running_version);
            push(&e);
            continue;
        }
        if (c->kind == CORE_K_START) {
            char v[64] = "";
            if (read_kv(c->out, "pid", v, sizeof v)) CAND_PID = (pid_t)atoi(v);
            read_kv(c->out, "ip", CAND_IP, sizeof CAND_IP);
            CAND_STARTED = 1;
            v[0] = 0;
            read_kv(c->out, "health_period", v, sizeof v);
            lg("START_DONE", "pid=%d ip=%s running=%d health_period_us=%s", (int)CAND_PID, CAND_IP, pid_alive(CAND_PID), v[0] ? v : "none");
            completion(c->txid, c->aid, c->kind, ok ? 1u : 2u, (uint32_t)pid_alive(CAND_PID));
        } else if (c->kind == CORE_K_STOP_GRACEFUL) {
            int alive = pid_alive(CAND_PID);
            lg("STOP_DONE", "mode=graceful running_after=%d", alive);
            completion(c->txid, c->aid, c->kind, ok ? 1u : 2u, (uint32_t)alive);
        } else
            completion(c->txid, c->aid, c->kind, ok ? 1u : 2u, (uint32_t)pid_alive(CAND_PID));
    }
}

/* ---------------------------------------------------------------- step */
static const char *const RNAME[] = {
    "none", "target_mismatch", "running_version_mismatch", "digest_mismatch", "precondition_timeout", "check_timeout",
    "journal_failed", "journal_timeout", "import_failed", "stage_failed", "start_failed", "candidate_crash",
    "action_timeout", "route_switch_failed", "mode_changed_at_switch", "mode_left_allowed", "evidence_fail",
    "protected_evidence_unknown", "offcpu_protected_unknown", "readiness_timeout", "evidence_unavailable",
    "watch_evidence_unavailable", "awaiting_first_sample", "never_published", "missing_heartbeat", "stale_sample",
    "probe_timeout", "not_ready", "unavailable", "incomplete", "route_in_transition", "mode_not_allowed", "error",
    "mismatch", "timeout", "mode_unavailable", "recovery"};
static const char *rname(uint32_t r) { return r < sizeof RNAME / sizeof RNAME[0] ? RNAME[r] : "?"; }

static void trace_flush(void)
{
    if (RM_ON && TR.len > TR_FLUSHED) { /* journal records as the core emitted them: the trace's "AC ... J" lines */
        const char *p = TRBUF + TR_FLUSHED, *e = TRBUF + TR.len;
        while (p < e) {
            const char *nl = memchr(p, '\n', (size_t)(e - p));
            size_t n = nl ? (size_t)(nl - p) : (size_t)(e - p);
            if (n > 3 && !strncmp(p, "AC ", 3)) {
                const char *j = strstr(p, " J rec=");
                if (j && j < p + n) {
                    char l[BRM_LINE];
                    size_t m = n < sizeof l - 1 ? n : sizeof l - 1;
                    memcpy(l, p, m);
                    l[m] = 0;
                    brm_journal(l);
                }
            }
            p += n + 1;
        }
    }
    if (TRF && TR.len > TR_FLUSHED) {
        fwrite(TRBUF + TR_FLUSHED, 1, TR.len - TR_FLUSHED, TRF);
        fflush(TRF);
        TR_FLUSHED = TR.len;
    }
    if (TR.len > TRACE_CAP - 65536) { /* keep the buffer bounded: restart it (the file holds everything) */
        core_trace_begin(&TR, TRBUF, TRACE_CAP);
        TR_FLUSHED = 0;
    }
}

static void handle_output(const core_output_t *o)
{
    for (uint32_t i = 0; i < o->n_trans; i++)
        lg("STATE", "from=%s to=%s", core_state_name(o->trans[i].from), core_state_name(o->trans[i].to));
    for (uint32_t i = 0; i < o->n_act; i++) {
        const core_action_t *a = &o->act[i];
        if (a->cls == CORE_ACT_J && a->j.type == CORE_J_DECISION) {
            static const char *const DN[] = {"update_request", "check_passed", "reject", "promote", "rollback", "commit",
                                             "terminal"};
            if (a->j.name == CORE_D_ROLLBACK || a->j.name == CORE_D_PROMOTE || a->j.name == CORE_D_REJECT) DECIDED = 1;
            LAST_DEC = a->j.name < 7 ? DN[a->j.name] : "?";
            LAST_REASON = rname(a->j.reason);
            lg("DECISION", "rec=%u name=%s reason=%s what_cls=%u what=%u fn=%d m1=%" PRId64 " m2=%" PRId64 " m3=%" PRId64
               " outcome=%s late_since_start=%" PRIu64 " warn_since_start=%" PRIu64,
               a->j.rec, a->j.name < 7 ? DN[a->j.name] : "?", rname(a->j.reason), a->j.what_cls, a->j.what,
               a->j.fn == CORE_NONE ? -1 : (int)a->j.fn, a->j.m1, a->j.m2, a->j.m3,
               a->j.name == CORE_D_TERMINAL ? core_state_name(a->j.outcome) : "-", GW_LATE_AFTER_START, GW_WARN_AFTER_START);
        } else if (a->cls == CORE_ACT_REPORT)
            lg("REPORT", "what=%u rec=%u", a->rep.what, a->rep.rec);
    }
    /* effects first (contain and kill never wait for /data), then the records and one fsync */
    for (uint32_t i = 0; i < o->n_act; i++)
        if (o->act[i].cls == CORE_ACT_EFF) effect(&o->act[i].eff);
    journal_records(o);
}

static void step(const core_event_t *e)
{
    int64_t now = bvq_now_us();
    int rc;
    if (now <= ST.last_now_us) now = ST.last_now_us; /* monotonic, never backwards */
    rc = core_step(&ST, e, now, &OUT);
    if (rc != CORE_OK) {
        lg("ERROR", "core_step rc=%d type=%u", rc, e->type);
        return;
    }
    STEPS++;
    core_trace_step(&TR, STEPS, now, e, &OUT);
    handle_output(&OUT);
}

static int terminal(uint32_t s);
static void rm_publish(int64_t tick_late)
{
    static brm_status_t s;
    if (!RM_ON) return;
    snprintf(s.run_id, sizeof s.run_id, "%.*s", (int)sizeof s.run_id - 1, O_RUN);
    snprintf(s.policy, sizeof s.policy, "%.*s", (int)sizeof s.policy - 1, O_POLICY);
    snprintf(s.state, sizeof s.state, "%.*s", (int)sizeof s.state - 1, core_state_name(ST.state));
    snprintf(s.cand_version, sizeof s.cand_version, "%.*s", (int)sizeof s.cand_version - 1, MF.version_to);
    snprintf(s.prev_version, sizeof s.prev_version, "%.*s", (int)sizeof s.prev_version - 1, MF.version_from);
    snprintf(s.cand_name, sizeof s.cand_name, "%.*s", (int)sizeof s.cand_name - 1, O_CAND);
    snprintf(s.prev_name, sizeof s.prev_name, "%.*s", (int)sizeof s.prev_name - 1, O_PREV);
    snprintf(s.prev_id, sizeof s.prev_id, "%.*s", (int)sizeof s.prev_id - 1, O_PREV_ID);
    snprintf(s.last_decision, sizeof s.last_decision, "%.*s", (int)sizeof s.last_decision - 1, LAST_DEC);
    snprintf(s.last_reason, sizeof s.last_reason, "%.*s", (int)sizeof s.last_reason - 1, LAST_REASON);
    snprintf(s.backend, sizeof s.backend, "%.*s", (int)sizeof s.backend - 1, BACKEND == CORE_BACKEND_CAND ? "CAND" : "PREV");
    s.placement_cpu = MF.cpu_affinity;
    s.placement_mask = MF.cpu_affinity < 32 ? 1u << MF.cpu_affinity : 0;
    s.recovered = (uint32_t)RECOVERED;
    s.terminal = (uint32_t)terminal(ST.state);
    s.durable_rec = JS.durable_rec;
    s.journal_broken = JS.broken;
    s.cand_pid = (int32_t)CAND_PID;
    s.sup_pid = (int32_t)getpid();
    s.steps = STEPS;
    s.gw_cycles = GW_ALL;
    s.gw_late = GW_LATE;
    s.gw_warn = GW_WARN;
    s.late_since_start = GW_LATE_AFTER_START;
    s.warn_since_start = GW_WARN_AFTER_START;
    s.late_before_decision = LATE_BEFORE_DECISION;
    s.cycles_after_contain = CYC_AFTER_CONTAIN;
    s.late_after_contain = LATE_AFTER_CONTAIN;
    s.warn_after_contain = WARN_AFTER_CONTAIN;
    s.tick_overruns = (uint64_t)tick_late;
    s.mono_us = bvq_now_us();
    s.t_us = s.mono_us - T0;
    brm_publish(&s);
}

static int terminal(uint32_t s) { return s == CORE_COMMITTED || s == CORE_REJECTED || s == CORE_ROLLED_BACK || s == CORE_ATTENTION; }

/* ---------------------------------------------------------------- setup */
static int load_manifest(void)
{
    static uint8_t buf[MF_INPUT_MAX + 1];
    size_t off = 0, n;
    FILE *f = fopen(O_MANIFEST, "rb");
    if (!f) return -1;
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    MF_RC = mf_parse(buf, n, PROF[0].allowed_cpu_mask, &MF, &off);
    if (MF_RC == MF_OK) MF_RC = mf_to_core(&MF, sim_ids, sim_n_ids, &MAN);
    lg("MANIFEST", "path=%s rc=%s off=%zu update_id=%s from=%s to=%s cpu=%u pkg=%s", O_MANIFEST, mf_err_name(MF_RC), off,
       MF.update_id, MF.version_from, MF.version_to, MF.cpu_affinity, MF.pkg_file);
    return MF_RC == MF_OK ? 0 : -1;
}

static void config_init(void)
{
    memset(&CFG, 0, sizeof CFG);
    CFG.journal_timeout_ms = 500;
    CFG.check_timeout_ms = 10000;
    CFG.import_timeout_ms = 15000;
    CFG.stage_timeout_ms = 20000;
    CFG.start_timeout_ms = 20000;
    CFG.route_switch_timeout_ms = 100;
    CFG.remove_timeout_ms = 5000;
    CFG.contain_timeout_ms = 100;
    CFG.route_restore_timeout_ms = 100;
    CFG.stop_grace_ms = 1500; /* graceful qcmctl stop deadline, then kill() (A15) */
    CFG.stop_forced_timeout_ms = 500;
    CFG.ready_max_age_ms = 1000;
    CFG.ignored_note_cap = 16;
    CFG.act_cap = 16;
    CFG.mode_max_age_ms = 3000;
    CFG.policy_mode = POLICY;
    memset(PROF, 0, sizeof PROF);
    PROF[0].cpu = 1;
    PROF[0].period_us = 10000;
    PROF[0].deadline_us = DEADLINE_US;
    PROF[0].warn_us = WARN_US;
    PROF[0].safety_relevant = 1;
    PROF[0].window_ms = 1000;
    PROF[0].budget_samples = WIN_N;
    PROF[0].max_misses = 0;
    PROF[0].has_warn_budget = 1;
    PROF[0].max_warnings = 0;
    PROF[0].max_age_ms = 30;
    PROF[0].unknown_reaction_ms = 50;
    PROF[0].allowed_cpu_mask = 0xAu; /* CPUs {1, 3} (config/functions.json) */
}

static int abilities(void)
{
    const unsigned A = PROCMGR_ADN_ROOT | PROCMGR_AOP_ALLOW | PROCMGR_AOP_LOCK;
    int rc = procmgr_ability(0, A | PROCMGR_AID_PRIORITY, A | PROCMGR_AID_SCHEDULE, A | PROCMGR_AID_SIGNAL, PROCMGR_AID_EOL);
    lg("ABILITIES", "call=procmgr_ability(PRIORITY,SCHEDULE,SIGNAL: ADN_ROOT|AOP_ALLOW|AOP_LOCK) rc=%d(%s)", rc,
       rc ? strerror(rc) : "EOK");
    return rc;
}

/* recovery (HAM restart): returns 1 if core_recover ran */
static int recover(void)
{
    static uint8_t buf[JBUF];
    j_recovery_t r;
    core_recovery_in_t in;
    j_reader_t rd;
    j_record_t rec;
    ssize_t n;
    int fd = open(O_JOURNAL, O_RDWR);
    if (fd < 0) return 0;
    n = read(fd, buf, sizeof buf);
    if (n <= 0 || j_recovery_input(buf, (size_t)n, BOOT, &r) != J_OK || !r.has_tx || r.has_terminal) {
        lg("RECOVER", "journal=%s bytes=%zd has_tx=%u has_terminal=%u action=none", O_JOURNAL, n, n > 0 ? r.has_tx : 0,
           n > 0 ? r.has_terminal : 0);
        close(fd);
        return n > 0 ? -1 : 0;
    }
    memset(&in, 0, sizeof in);
    in.has_tx = r.has_tx;
    in.txid = r.txid;
    in.last_rec = r.last_rec;
    in.max_aid = r.max_aid;
    in.intent_mask = r.intent_mask;
    in.has_terminal = r.has_terminal;
    in.has_recovery = r.has_rollback && r.rollback_reason == CORE_R_RECOVERY;
    in.route_restore = r.rb_route_restore;
    in.stop_graceful = r.rb_stop_graceful;
    in.stop_forced = r.rb_stop_forced;
    j_reader_init(&rd, buf, (size_t)n);
    while (j_reader_next(&rd, &rec))
        ;
    if (ftruncate(fd, (off_t)rd.off) != 0 || lseek(fd, 0, SEEK_END) < 0 || j_writer_resume(&JW, &rd) != J_OK) {
        lg("ERROR", "what=journal_resume");
        close(fd);
        return -1;
    }
    JFD = fd;
    j_sync_init(&JS);
    JS.last_rec = r.last_rec;
    JS.durable_rec = r.last_rec;
    if (core_init(&ST, r.txid, 1, PROF, &CFG, bvq_now_us()) != CORE_OK) return -1;
    lg("RECOVER", "journal=%s bytes=%zd valid_len=%zu txid=%u last_state=%s last_rec=%u intent_mask=0x%x has_rollback=%u "
       "cross_boot=%u action=core_recover",
       O_JOURNAL, n, rd.off, r.txid, core_state_name(r.last_state), r.last_rec, r.intent_mask, r.has_rollback, r.cross_boot);
    core_trace_init_line_p(&TR, bvq_now_us(), r.txid, 1, POLICY);
    {
        /* the candidate's identity after a restart, BEFORE core_recover may ask for containment */
        char v[64] = "";
        int stt;
        pid_t hp = spawn_helper("pid", O_CAND, NULL, "/tmp/ballast_dlive/recover.pid.out");
        if (hp > 0) waitpid(hp, &stt, 0);
        if (read_kv("/tmp/ballast_dlive/recover.pid.out", "pid", v, sizeof v)) CAND_PID = (pid_t)atoi(v);
        read_kv("/tmp/ballast_dlive/recover.pid.out", "ip", CAND_IP, sizeof CAND_IP);
        CAND_START_MONO = bvq_now_us();
        lg("RECOVER", "candidate_pid=%d alive=%d (identity re-read from qcmctl after restart)", (int)CAND_PID, pid_alive(CAND_PID));
    }
    {
        int64_t now = bvq_now_us();
        int rc = core_recover(&ST, &in, now, &OUT);
        if (rc != CORE_OK) {
            lg("ERROR", "core_recover rc=%d", rc);
            return -1;
        }
        STEPS++;
        core_trace_recover(&TR, STEPS, now, &in, &OUT);
        handle_output(&OUT);
    }
    return 1;
}

static const char *arg(int argc, char **argv, const char *k)
{
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], k)) return argv[i + 1];
    return NULL;
}

int main(int argc, char **argv)
{
    char place[256], path[256];
    const char *s;
    pthread_t evt;
    int recovered;
    T0 = bvq_now_us();
    O_RUN = arg(argc, argv, "--run-id");
    if ((s = arg(argc, argv, "--policy"))) O_POLICY = s;
    O_MANIFEST = arg(argc, argv, "--manifest");
    O_CAND = arg(argc, argv, "--cand");
    O_CAND_JSON = arg(argc, argv, "--cand-json");
    O_PREV = arg(argc, argv, "--prev");
    O_JOURNAL = arg(argc, argv, "--journal");
    O_PKG = arg(argc, argv, "--pkg");
    if ((s = arg(argc, argv, "--helper"))) O_HELPER = s;
    if ((s = arg(argc, argv, "--observe-s"))) O_OBSERVE_S = atol(s);
    if ((s = arg(argc, argv, "--max-s"))) O_MAX_S = atol(s);
    if ((s = arg(argc, argv, "--prev-id"))) O_PREV_ID = s;
    RM_ON = -1; /* opt-in (PROMPT 30 E1 check: results/logs/e1-decision-path.txt) */
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--resmgr")) RM_ON = 0;
    if (!O_RUN || !O_MANIFEST || !O_CAND || !O_CAND_JSON || !O_PREV || !O_JOURNAL ||
        (strcmp(O_POLICY, "ballast") && strcmp(O_POLICY, "readiness_only"))) {
        fprintf(stderr, "usage: ballastd --run-id ID --policy ballast|readiness_only --manifest F --cand NAME --cand-json F "
                        "--prev NAME --journal F [--observe-s N] [--max-s N] [--helper F] [--prev-id ID] [--resmgr]\n");
        return 2;
    }
    POLICY = strcmp(O_POLICY, "ballast") ? CORE_POLICY_READINESS_ONLY : CORE_POLICY_FULL;
    mkdir("/tmp/ballast_dlive", 0755);
    snprintf(path, sizeof path, "/tmp/ballast_dlive/%s.ballastd.log", O_RUN);
    LOG = fopen(path, "a");
    if (!LOG) return 3;
    boot_id();
    lg("PROCESS", "pid=%d run_id=%s policy=%s boot_id=%s euid=%d", (int)getpid(), O_RUN, O_POLICY, BOOT_STR, (int)geteuid());
    /* placement: CPU 2, FIFO 70 (> 63 needs PROCMGR_AID_PRIORITY, root) */
    int prc = bvq_place((int)O_CPU, (int)O_PRIO, place, sizeof place);
    lg("PLACEMENT", "cpu=%ld prio=%ld rc=%d readback=%s", O_CPU, O_PRIO, prc, place);
    if (prc) return 3;
    if (abilities()) return 4;
    bvq_lock_memory();
    TRBUF = calloc(1, TRACE_CAP);
    snprintf(path, sizeof path, "/tmp/ballast_dlive/%s.trace", O_RUN);
    TRF = fopen(path, "a");
    if (!TRBUF || !TRF) return 3;
    core_trace_begin(&TR, TRBUF, TRACE_CAP);
    config_init();
    if (load_manifest() != 0) lg("WARN", "manifest_invalid: the core receives a zeroed manifest and rejects it");
    rings_attach();
    MAIN_T = pthread_self();
    if (RM_ON == 0) {
        int rrc = brm_start(10);
        RM_ON = rrc == 0;
        lg("RESMGR", "paths=/dev/ballast/status,/dev/ballast/journal,/dev/ballast/events rc=%d(%s) thread=SCHED_OTHER/10 "
           "channel=FIXED_PRIORITY write=none(no operator-abort event in the core)", rrc, rrc ? strerror(rrc) : "EOK");
    } else {
        RM_ON = 0;
        lg("RESMGR", "disabled=default(opt-in with --resmgr)");
    }
    pthread_attr_t pa;
    struct sched_param sp = {0};
    pthread_attr_init(&pa);
    pthread_attr_setinheritsched(&pa, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&pa, SCHED_OTHER);
    sp.sched_priority = 10;
    pthread_attr_setschedparam(&pa, &sp);
    pthread_create(&evt, &pa, ev_thread, NULL);

    recovered = recover();
    if (recovered < 0) {
        lg("EXIT", "reason=recovery_refused");
        return 5;
    }
    if (recovered == 1) {
        RECOVERED = 1;
        lg("RECOVER", "continuing the loop after core_recover");
    } else {
        JFD = open(O_JOURNAL, O_RDWR | O_CREAT | O_EXCL, 0640);
        if (JFD < 0) {
            lg("EXIT", "reason=journal_open errno=%s", strerror(errno));
            return 3;
        }
        j_writer_init(&JW);
        j_sync_init(&JS);
        j_header_t h = {POLICY, 1, j_config_digest(&CFG, PROF, 1)};
        size_t len = 0;
        if (j_writer_header(&JW, &h, BOOT, bvq_now_us(), JB, sizeof JB, &len) != J_OK || write(JFD, JB, len) != (ssize_t)len ||
            fsync(JFD) != 0) {
            lg("EXIT", "reason=journal_header");
            return 3;
        }
        if (core_init(&ST, TXID, 1, PROF, &CFG, bvq_now_us()) != CORE_OK) {
            lg("EXIT", "reason=core_init");
            return 3;
        }
        core_trace_init_line_p(&TR, bvq_now_us(), TXID, 1, POLICY);
        core_event_t e = {0};
        e.type = CORE_EV_START;
        e.manifest = MAN;
        push(&e);
        lg("ROLLOUT", "candidate=%s previous=%s manifest=%s journal=%s", MF.version_to, MF.version_from, O_MANIFEST, O_JOURNAL);
    }

    int64_t next = bvq_now_us(), term_at = -1, end_at = T0 + O_MAX_S * 1000000;
    int64_t last_mode_emit = 0, last_cand_ts = -1, tick_late = 0;
    int check_issued = recovered == 1;
    uint32_t last_state = ST.state;
    while (1) {
        int64_t now;
        next += TICK_US;
        bvq_sleep_until_us(next, NULL);
        now = bvq_now_us();
        if (now - next > TICK_US) tick_late++;
        rings_attach();
        children_poll();
        /* CHECK: the adapter's observations for the core's CHECK state (first time the core is in CHECK) */
        if (!check_issued && ST.state == CORE_CHECK) {
            check_issued = 1;
            child_new("check", O_PKG ? O_PKG : MF.pkg_file, O_PREV, 0, 0, TXID, 1);
        }
        if (PLR) plant_poll();
        if (PL_TS >= 0 && now - last_mode_emit >= 100000) {
            core_event_t e = {0};
            e.type = CORE_EV_MODE;
            e.mode = PL_MODE;
            e.mode_seq = PL_MODE_SEQ;
            e.ts_us = PL_TS <= now ? PL_TS : now;
            push(&e);
            last_mode_emit = now;
        }
        if (gw_poll() && WIN_FILL > 0) {
            core_event_t e = {0};
            uint32_t late = 0, warn = 0;
            for (unsigned i = 0; i < WIN_FILL; i++) {
                late += (uint32_t)WIN[i].late;
                warn += (uint32_t)WIN[i].warn;
            }
            e.type = CORE_EV_SMP;
            e.sig = CORE_SIG_FN;
            e.fn = 0;
            e.ts_us = LAST_GW_TS <= now ? LAST_GW_TS : now;
            e.a = WIN_FILL;
            e.b = late;
            e.c = warn;
            push(&e);
        }
        pthread_mutex_lock(&EM);
        if (EVD.valid && EVD.ts != last_cand_ts) {
            core_event_t e = {0};
            last_cand_ts = EVD.ts;
            e.type = CORE_EV_SMP;
            e.fn = CORE_NONE;
            e.ts_us = EVD.ts;
            e.sig = CORE_SIG_READY;
            e.a = EVD.ready;
            push(&e);
            e.sig = CORE_SIG_ALIVE;
            e.a = EVD.alive;
            push(&e);
            e.sig = CORE_SIG_PRIORITY;
            e.a = EVD.prio_a;
            e.b = EVD.prio_b;
            push(&e);
            e.sig = CORE_SIG_ROUTE;
            e.a = CORE_OBSERVED;
            e.b = BACKEND;
            push(&e);
        }
        {
            static int health_logged;
            if (!health_logged && EVD.valid && EVD.ready == CORE_READY) {
                health_logged = 1;
                lg("HEALTH", "ready=1 http=%d %s", EVD.http, EVD.health);
            }
        }
        pthread_mutex_unlock(&EM);
        {
            core_event_t e = {0};
            e.type = CORE_EV_TICK;
            push(&e);
        }
        while (QN) {
            core_event_t e = Q[QH];
            QH = (QH + 1) % MAXQ;
            QN--;
            step(&e);
        }
        trace_flush();
        rm_publish(tick_late);
        if (ST.state != last_state) last_state = ST.state;
        if (terminal(ST.state) && term_at < 0) {
            term_at = now;
            lg("TERMINAL", "state=%s observe_s=%ld", core_state_name(ST.state), O_OBSERVE_S);
        }
        if (term_at >= 0 && now - term_at >= O_OBSERVE_S * 1000000) break;
        if (now > end_at) {
            lg("WARN", "what=max_runtime_reached state=%s", core_state_name(ST.state));
            break;
        }
    }
    lg("COUNTS", "gw_cycles=%" PRIu64 " gw_late=%" PRIu64 " gw_warn=%" PRIu64 " late_since_start=%" PRIu64
       " warn_since_start=%" PRIu64 " late_before_decision=%" PRIu64 " cycles_after_contain=%" PRIu64
       " late_after_contain=%" PRIu64 " warn_after_contain=%" PRIu64 " tick_overruns=%" PRId64 " gw_dropped=%" PRIu64,
       GW_ALL, GW_LATE, GW_WARN, GW_LATE_AFTER_START, GW_WARN_AFTER_START, LATE_BEFORE_DECISION, CYC_AFTER_CONTAIN,
       LATE_AFTER_CONTAIN, WARN_AFTER_CONTAIN, tick_late, GWC.dropped);
    lg("EXIT", "state=%s steps=%" PRIu64, core_state_name(ST.state), STEPS);
    atomic_store(&STOP_EV, 1);
    pthread_join(evt, NULL);
    trace_flush();
    if (JFD >= 0) close(JFD);
    return 0;
}
