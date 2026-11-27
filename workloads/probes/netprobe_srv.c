/* netprobe_srv: TCP reachability probe server run inside a container (A7 N1-N3, plan §5.5).
 *
 *   netprobe_srv --port N [--hold]
 *   (or, when an option is absent, the environment: NETPROBE_PORT=N, NETPROBE_MODE=hold|reply)
 *
 * Listens on 0.0.0.0:N. Default (reply) mode: for each accepted connection, writes exactly one line
 * "netprobe v1 <pid>\n" and closes. --hold mode: echoes everything it reads back to the peer until the
 * peer closes or an error occurs (one connection at a time), to show how an established connection
 * behaves when the container is stopped or the pod removed.
 * Every event is logged to stdout as one line with a CLOCK_MONOTONIC timestamp in ns:
 *   "netprobe ev=<listen|accept|reply|hold_open|hold_close|error> t_ns=<n> ...".
 * The port and mode come from the container configuration (args or envs), never from a constant.
 * Exit: 2 on bad usage, 3 on a socket setup error; otherwise it runs until it is signalled.
 *
 *   netprobe_srv --write-test PATH...       (A7: read-only check of the host-path mounts; run with
 *                                            qcmctl container exec inside the container, then exits)
 * For each PATH it NEVER writes data. A directory: try mkdir(PATH/ballast_wtest_<pid>) and
 * open(PATH/ballast_wtest_<pid>, O_WRONLY|O_CREAT|O_EXCL); anything created is removed again at once
 * and reported as WRITABLE. A file: try open(PATH, O_WRONLY) without O_TRUNC/O_APPEND and close it
 * without writing; success is reported as WRITABLE. Prints one "WTEST path= kind= op= rc= errno=
 * verdict=" line per attempt and "WTEST-SUMMARY writable=<n>"; exit 0 if nothing was writable, 1 if
 * anything was.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define NETPROBE_VERSION "v1"

static long long now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static void ev(const char *what, const char *fmt, const char *detail)
{
    printf("netprobe ev=%s t_ns=%lld pid=%d %s%s\n", what, now_ns(), (int)getpid(), fmt ? fmt : "", detail ? detail : "");
    fflush(stdout);
}

static int parse_port(const char *s)
{
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (!s[0] || *end || v < 1 || v > 65535) return -1;
    return (int)v;
}

static void wline(const char *path, const char *kind, const char *op, int rc, int err, int *writable)
{
    if (rc == 0) (*writable)++;
    printf("WTEST path=%s kind=%s op=%s rc=%d errno=%d(%s) uid=%d verdict=%s\n", path, kind, op, rc, rc ? err : 0, rc ? strerror(err) : "EOK",
           (int)getuid(), rc == 0 ? "WRITABLE" : "refused");
}

static int write_test(int n, char **paths)
{
    int writable = 0;
    for (int i = 0; i < n; i++) {
        struct stat st;
        if (stat(paths[i], &st) != 0) {
            printf("WTEST path=%s kind=missing op=stat rc=-1 errno=%d(%s) uid=%d verdict=missing\n", paths[i], errno, strerror(errno), (int)getuid());
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            char p[512];
            snprintf(p, sizeof p, "%s/ballast_wtest_%d", paths[i], (int)getpid());
            int rc = mkdir(p, 0700);
            int e = errno;
            if (rc == 0) rmdir(p);
            wline(paths[i], "dir", "mkdir", rc, e, &writable);
            int fd = open(p, O_WRONLY | O_CREAT | O_EXCL, 0600);
            e = errno;
            if (fd >= 0) { close(fd); unlink(p); }
            wline(paths[i], "dir", "create", fd >= 0 ? 0 : -1, e, &writable);
        } else {
            int fd = open(paths[i], O_WRONLY); /* no O_TRUNC, no O_APPEND, never written */
            int e = errno;
            if (fd >= 0) close(fd);
            wline(paths[i], "file", "open_wronly", fd >= 0 ? 0 : -1, e, &writable);
        }
    }
    printf("WTEST-SUMMARY writable=%d paths=%d\n", writable, n);
    fflush(stdout);
    return writable ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && strcmp(argv[1], "--write-test") == 0) return write_test(argc - 2, &argv[2]);
    int port = -1, hold = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) port = parse_port(argv[++i]);
        else if (strcmp(argv[i], "--hold") == 0) hold = 1;
        else {
            fprintf(stderr, "usage: netprobe_srv --port N [--hold]  (or env NETPROBE_PORT, NETPROBE_MODE=hold|reply)\n");
            return 2;
        }
    }
    const char *e;
    if (port < 0 && (e = getenv("NETPROBE_PORT")) != NULL) port = parse_port(e);
    if (hold < 0 && (e = getenv("NETPROBE_MODE")) != NULL) {
        if (strcmp(e, "hold") == 0) hold = 1;
        else if (strcmp(e, "reply") == 0) hold = 0;
        else { fprintf(stderr, "netprobe_srv: NETPROBE_MODE must be hold or reply\n"); return 2; }
    }
    if (hold < 0) hold = 0;
    if (port < 0) { fprintf(stderr, "netprobe_srv: no valid port (--port or NETPROBE_PORT)\n"); return 2; }
    signal(SIGPIPE, SIG_IGN);

    int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) { fprintf(stderr, "netprobe_srv: socket: %s\n", strerror(errno)); return 3; }
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((uint16_t)port);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0) { fprintf(stderr, "netprobe_srv: bind %d: %s\n", port, strerror(errno)); return 3; }
    if (listen(ls, 8) != 0) { fprintf(stderr, "netprobe_srv: listen: %s\n", strerror(errno)); return 3; }
    char d[128];
    snprintf(d, sizeof d, "port=%d mode=%s version=%s uid=%d", port, hold ? "hold" : "reply", NETPROBE_VERSION, (int)getuid());
    ev("listen", d, NULL);

    for (;;) {
        struct sockaddr_in peer;
        socklen_t pl = sizeof peer;
        int c = accept(ls, (struct sockaddr *)&peer, &pl);
        if (c < 0) {
            if (errno == EINTR) continue;
            snprintf(d, sizeof d, "op=accept errno=%d (%s)", errno, strerror(errno));
            ev("error", d, NULL);
            continue;
        }
        char ip[INET_ADDRSTRLEN] = "?";
        inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof ip);
        snprintf(d, sizeof d, "peer=%s:%d", ip, (int)ntohs(peer.sin_port));
        ev("accept", d, NULL);
        if (!hold) {
            char line[64];
            int n = snprintf(line, sizeof line, "netprobe %s %d\n", NETPROBE_VERSION, (int)getpid());
            ssize_t w = write(c, line, (size_t)n);
            snprintf(d, sizeof d, "bytes=%zd", w);
            ev("reply", d, NULL);
            close(c);
            continue;
        }
        ev("hold_open", d, NULL);
        char buf[512];
        long long total = 0;
        for (;;) {
            ssize_t r = read(c, buf, sizeof buf);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) {
                snprintf(d, sizeof d, "read=%zd errno=%d bytes_echoed=%lld", r, r < 0 ? errno : 0, total);
                break;
            }
            ssize_t w = write(c, buf, (size_t)r);
            if (w != r) {
                snprintf(d, sizeof d, "write=%zd errno=%d bytes_echoed=%lld", w, errno, total);
                break;
            }
            total += r;
        }
        ev("hold_close", d, NULL);
        close(c);
    }
}
