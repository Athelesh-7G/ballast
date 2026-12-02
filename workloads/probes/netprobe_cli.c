/* netprobe_cli: native TCP client for the A7 pod-IP probes (N1-N3, plan §5.5). Not a container image.
 *
 *   netprobe_cli once IP PORT TIMEOUT_MS
 *       Non-blocking connect bounded by TIMEOUT_MS, then read the reply line until EOF (same bound).
 *       Prints one line: "RESULT mode=once ip= port= uid= connect=<ok|refused|timeout|error> errno=
 *       connect_us= reply=<line or -> read=<eof|timeout|error> total_us=".
 *   netprobe_cli hold IP PORT TIMEOUT_MS -- CMD [ARGS...]
 *       Connect (bounded), check one echo round trip ("ping\n"), then posix_spawn CMD (for example
 *       qcmctl container stop / pod remove) and keep sending "ping\n" every 100 ms while watching the
 *       socket for at most TIMEOUT_MS after CMD started. Prints the CMD exit status and time, and the
 *       first socket event: eof (read 0), rst (ECONNRESET), error (other errno), or timeout (no event).
 *       All times are CLOCK_MONOTONIC on the target, relative to CMD start, in µs.
 * Exit: 0 when the probe ran (whatever the connection outcome), 2 bad usage, 3 setup error.
 */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static long long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

/* Bounded non-blocking connect. Returns fd (blocking again) or -1 with *outcome set. */
static int bounded_connect(const char *ip, int port, int timeout_ms, const char **outcome, int *err, long long *us)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) { *outcome = "error"; *err = EINVAL; return -1; }
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { *outcome = "error"; *err = errno; return -1; }
    int fl = fcntl(s, F_GETFL);
    fcntl(s, F_SETFL, fl | O_NONBLOCK);
    long long t0 = now_us();
    int rc = connect(s, (struct sockaddr *)&a, sizeof a);
    *err = 0;
    if (rc != 0 && errno != EINPROGRESS) {
        *err = errno;
    } else if (rc != 0) {
        struct pollfd p = {s, POLLOUT, 0};
        int pr = poll(&p, 1, timeout_ms);
        if (pr == 0) {
            *us = now_us() - t0;
            *outcome = "timeout";
            *err = ETIMEDOUT;
            close(s);
            return -1;
        }
        int so = 0;
        socklen_t sl = sizeof so;
        getsockopt(s, SOL_SOCKET, SO_ERROR, &so, &sl);
        *err = pr < 0 ? errno : so;
    }
    *us = now_us() - t0;
    if (*err != 0) {
        *outcome = (*err == ECONNREFUSED) ? "refused" : (*err == ETIMEDOUT ? "timeout" : "error");
        close(s);
        return -1;
    }
    fcntl(s, F_SETFL, fl);
    *outcome = "ok";
    return s;
}

static int do_once(const char *ip, int port, int to)
{
    const char *oc;
    int err;
    long long cus = 0, t0 = now_us();
    int s = bounded_connect(ip, port, to, &oc, &err, &cus);
    char reply[256] = "-";
    const char *rd = "-";
    if (s >= 0) {
        size_t n = 0;
        rd = "timeout";
        for (;;) {
            struct pollfd p = {s, POLLIN, 0};
            long long left = to - (now_us() - t0) / 1000;
            if (left <= 0 || poll(&p, 1, (int)left) <= 0) break;
            ssize_t r = read(s, reply + n, sizeof reply - 1 - n);
            if (r == 0) { rd = "eof"; break; }
            if (r < 0) { rd = "error"; break; }
            n += (size_t)r;
            if (n >= sizeof reply - 1) break;
        }
        reply[n] = '\0';
        char *nl = strchr(reply, '\n');
        if (nl) *nl = '\0';
        if (n == 0) strcpy(reply, "-");
        close(s);
    }
    printf("RESULT mode=once ip=%s port=%d uid=%d connect=%s errno=%d(%s) connect_us=%lld reply=\"%s\" read=%s total_us=%lld\n", ip, port,
           (int)getuid(), oc, err, err ? strerror(err) : "EOK", cus, reply, rd, now_us() - t0);
    return 0;
}

static int do_hold(const char *ip, int port, int to, char **cmd)
{
    signal(SIGPIPE, SIG_IGN);
    const char *oc;
    int err;
    long long cus = 0;
    int s = bounded_connect(ip, port, to, &oc, &err, &cus);
    if (s < 0) {
        printf("RESULT mode=hold ip=%s port=%d connect=%s errno=%d(%s) connect_us=%lld cmd=not-run\n", ip, port, oc, err, strerror(err), cus);
        return 0;
    }
    char buf[256];
    if (write(s, "ping\n", 5) != 5) { printf("RESULT mode=hold connect=ok first_ping=write_error errno=%d cmd=not-run\n", errno); close(s); return 0; }
    struct pollfd p0 = {s, POLLIN, 0};
    if (poll(&p0, 1, to) <= 0 || read(s, buf, sizeof buf) <= 0) {
        printf("RESULT mode=hold connect=ok first_echo=none cmd=not-run\n");
        close(s);
        return 0;
    }
    pid_t cp;
    long long t0 = now_us();
    int sr = posix_spawnp(&cp, cmd[0], NULL, NULL, cmd, environ);
    if (sr != 0) { printf("RESULT mode=hold connect=ok cmd=spawn_failed errno=%d(%s)\n", sr, strerror(sr)); close(s); return 3; }
    int cmd_done = 0, cmd_status = 0;
    long long cmd_us = -1, ev_us = -1, last_ping = t0;
    const char *evname = "timeout";
    int ev_errno = 0;
    long long echoed = 0;
    for (;;) {
        long long now = now_us();
        if (!cmd_done) {
            pid_t w = waitpid(cp, &cmd_status, WNOHANG);
            if (w == cp) { cmd_done = 1; cmd_us = now - t0; }
        }
        if (now - t0 > (long long)to * 1000) break;
        if (now - last_ping >= 100000) {
            last_ping = now;
            if (write(s, "ping\n", 5) < 0) {
                ev_errno = errno;
                evname = (errno == ECONNRESET || errno == EPIPE) ? "rst_on_write" : "write_error";
                ev_us = now - t0;
                break;
            }
        }
        struct pollfd p = {s, POLLIN, 0};
        int pr = poll(&p, 1, 20);
        if (pr > 0) {
            ssize_t r = read(s, buf, sizeof buf);
            if (r > 0) { echoed += r; continue; }
            ev_us = now_us() - t0;
            if (r == 0) evname = "eof";
            else { ev_errno = errno; evname = errno == ECONNRESET ? "rst" : "error"; }
            break;
        }
    }
    /* make sure the command has finished (bounded by its own timeout; wait here) */
    if (!cmd_done) {
        if (waitpid(cp, &cmd_status, 0) == cp) cmd_us = now_us() - t0;
    }
    close(s);
    printf("RESULT mode=hold ip=%s port=%d uid=%d connect=ok connect_us=%lld cmd=\"%s\" cmd_exit=%d cmd_us=%lld event=%s event_errno=%d(%s) event_us=%lld "
           "bytes_echoed=%lld watch_ms=%d\n",
           ip, port, (int)getuid(), cus, cmd[0], WIFEXITED(cmd_status) ? WEXITSTATUS(cmd_status) : -1, cmd_us, evname, ev_errno,
           ev_errno ? strerror(ev_errno) : "EOK", ev_us, echoed, to);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 5) {
        int port = atoi(argv[3]), to = atoi(argv[4]);
        if (port < 1 || port > 65535 || to < 1 || to > 60000) goto usage;
        if (strcmp(argv[1], "once") == 0 && argc == 5) return do_once(argv[2], port, to);
        if (strcmp(argv[1], "hold") == 0 && argc >= 7 && strcmp(argv[5], "--") == 0) return do_hold(argv[2], port, to, &argv[6]);
    }
usage:
    fprintf(stderr, "usage: netprobe_cli once IP PORT TIMEOUT_MS | hold IP PORT TIMEOUT_MS -- CMD [ARGS...]\n");
    return 2;
}
