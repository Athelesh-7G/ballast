/* status_rm.c: a minimal read-only resource manager (Step 3). It registers the path
 * /dev/codelab/status with the process manager; every read() returns one line of text built
 * from the victim's counters. Registering a path needs root (PROCMGR_AID_PATHSPACE).
 * The path disappears automatically when the process exits. */
#include "codelab.h" /* first: it defines _QNX_SOURCE */
#include <stdlib.h>
struct _iofunc_ocb; /* tell the resmgr headers our handlers take an iofunc_ocb_t * (not void *) */
#define RESMGR_OCB_T struct _iofunc_ocb
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/stat.h>

static resmgr_connect_funcs_t CF; /* open, unlink, ... : library defaults */
static resmgr_io_funcs_t IOF;     /* read, write, stat, ...: defaults except read */
static iofunc_attr_t ATTR;        /* the one file: mode, owner, size, ... */
static char TXT[256];             /* reply buffer: must outlive io_read (the reply is sent after it returns) */

/* io_read: build the text, then hand back the part from the client's offset onwards. */
static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL); /* opened for reading? */
    if (st != EOK) return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;

    struct vstats s;
    pthread_mutex_lock(&VM); /* a consistent snapshot of the counters */
    s = V;
    pthread_mutex_unlock(&VM);
    int len = snprintf(TXT, sizeof TXT,
                       "pid=%d cpu=%d prio=%d period_us=%d cycles=%llu late_over_%dus=%llu "
                       "worst_late_us=%lld last_second_worst_us=%lld\n",
                       (int)getpid(), s.cpu, s.prio, s.period_us, (unsigned long long)s.cycles, LATE_US,
                       (unsigned long long)s.late, (long long)s.max_late_us, (long long)s.win_max_us);
    if (len < 0) return EIO;
    if (len >= (int)sizeof TXT) len = (int)sizeof TXT - 1;

    /* the text is regenerated on each read; offset > 0 continues it, offset >= len is EOF */
    size_t off = (size_t)ocb->offset < (size_t)len ? (size_t)ocb->offset : (size_t)len;
    size_t n = (size_t)len - off;
    if (n > _IO_READ_GET_NBYTES(msg)) n = _IO_READ_GET_NBYTES(msg);
    ocb->offset += (off_t)n;
    _IO_SET_READ_NBYTES(ctp, (long)n);
    return _RESMGR_PTR(ctp, TXT + off, n);
}

static void *rm_loop(void *arg)
{
    dispatch_context_t *ctp = arg;
    for (;;) {
        if (dispatch_block(ctp) == NULL) continue; /* wait for a message (open, read, close, ...) */
        dispatch_handler(ctp);                     /* call the matching handler */
    }
    return NULL;
}

int rm_start(void)
{
    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) return errno;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &CF, _RESMGR_IO_NFUNCS, &IOF);
    IOF.read = io_read;
    iofunc_attr_init(&ATTR, S_IFREG | 0444, NULL, NULL); /* a read-only regular file */
    resmgr_attr_t ra;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 2048;
    if (resmgr_attach(dpp, &ra, "/dev/codelab/status", _FTYPE_ANY, 0, &CF, &IOF, &ATTR) == -1) return errno;
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) return errno ? errno : ENOMEM;

    /* The server thread runs at SCHED_OTHER 10 so a reader never competes with the victim loop. */
    pthread_attr_t pa;
    struct sched_param sp = {.sched_priority = 10};
    pthread_attr_init(&pa);
    pthread_attr_setinheritsched(&pa, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&pa, SCHED_OTHER);
    pthread_attr_setschedparam(&pa, &sp);
    pthread_attr_setdetachstate(&pa, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    return pthread_create(&t, &pa, rm_loop, ctp);
}
