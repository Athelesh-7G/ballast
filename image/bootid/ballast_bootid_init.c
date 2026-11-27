/* ballast_bootid_init: create the per-boot Ballast boot ID (plan §7.1, step A).
 *
 *   ballast_bootid_init [--out PATH] [--source PATH]
 *
 * Defaults: --out BALLAST_BOOT_ID_DEFAULT_PATH, --source /dev/urandom.
 * - Already present and well-formed: exit 0, change nothing (idempotent within a boot).
 * - Present but malformed: exit 4, change nothing (never repaired silently).
 * - Otherwise read exactly 16 bytes from --source (short reads and all-zero data are
 *   failures), then publish with open(O_CREAT|O_EXCL) and one full write of 33 bytes,
 *   then fchmod 0444. /dev/shmem has no rename(2) (ENOSYS), so no temp+rename; on any
 *   failure after the create, the file is unlinked so nothing is left at --out.
 * - Every failure: one diagnostic line on stderr, non-zero exit. Boot continues
 *   either way (post_start does not depend on the exit status).
 */
#define _POSIX_C_SOURCE 200809L

#include "ballast_boot_id.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

enum {
    EXIT_OK = 0,
    EXIT_USAGE = 2,
    EXIT_SOURCE = 3,    /* cannot open/read the entropy source, short read, all zero */
    EXIT_MALFORMED = 4, /* --out exists but is not a well-formed boot ID file */
    EXIT_PUBLISH = 5    /* cannot create/write/chmod --out (nothing left behind) */
};

#define DEFAULT_SOURCE "/dev/urandom"

static const char *prog = "ballast_bootid_init";

static int fail(int code, const char *what, const char *path, int err)
{
    if (err != 0) {
        fprintf(stderr, "%s: %s %s: %s\n", prog, what, path, strerror(err));
    } else {
        fprintf(stderr, "%s: %s %s\n", prog, what, path);
    }
    return code;
}

/* Returns 1 if buf[0..len) is exactly 32 lowercase hex chars + '\n' and not all '0'. */
static int content_ok(const char *buf, size_t len)
{
    int nonzero = 0;
    if (len != BALLAST_BOOT_ID_FILE_BYTES || buf[BALLAST_BOOT_ID_HEX_CHARS] != '\n') {
        return 0;
    }
    for (size_t i = 0; i < BALLAST_BOOT_ID_HEX_CHARS; i++) {
        char c = buf[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return 0;
        }
        if (c != '0') {
            nonzero = 1;
        }
    }
    return nonzero;
}

/* 1 = well-formed, 0 = malformed, -1 = does not exist, -2 = cannot inspect (errno set). */
static int check_existing(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) {
        return (errno == ENOENT) ? -1 : -2;
    }
    if (!S_ISREG(st.st_mode) || (st.st_mode & 07777) != BALLAST_BOOT_ID_FILE_MODE ||
        st.st_size != BALLAST_BOOT_ID_FILE_BYTES) {
        return 0;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return -2;
    }
    char buf[BALLAST_BOOT_ID_FILE_BYTES + 1];
    size_t got = 0;
    for (;;) { /* read until EOF to also catch content beyond the expected size */
        ssize_t n = read(fd, buf + got, sizeof buf - got);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            int e = errno;
            close(fd);
            errno = e;
            return -2;
        }
        if (n == 0) {
            break;
        }
        got += (size_t)n;
        if (got == sizeof buf) {
            break; /* more bytes than a valid file holds */
        }
    }
    close(fd);
    return content_ok(buf, got);
}

static int read_exact(const char *path, unsigned char *out, size_t len, int *err)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        *err = errno;
        return -1;
    }
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, out + got, len - got);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            *err = (n < 0) ? errno : 0; /* 0 = short read (EOF) */
            close(fd);
            return -1;
        }
        got += (size_t)n;
    }
    close(fd);
    return 0;
}

int main(int argc, char **argv)
{
    const char *out = BALLAST_BOOT_ID_DEFAULT_PATH;
    const char *src = DEFAULT_SOURCE;

    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "--out") == 0 || strcmp(argv[i], "--source") == 0) && i + 1 < argc &&
            argv[i + 1][0] != '\0') {
            if (argv[i][2] == 'o') {
                out = argv[++i];
            } else {
                src = argv[++i];
            }
        } else {
            fprintf(stderr, "usage: %s [--out PATH] [--source PATH]\n", prog);
            return EXIT_USAGE;
        }
    }

    int st = check_existing(out);
    if (st == 1) {
        return EXIT_OK; /* already published this boot: change nothing */
    }
    if (st == 0) {
        return fail(EXIT_MALFORMED, "existing file is not a well-formed boot ID (left unchanged):", out, 0);
    }
    if (st == -2) {
        return fail(EXIT_MALFORMED, "cannot inspect existing", out, errno);
    }

    unsigned char raw[BALLAST_BOOT_ID_RAW_BYTES];
    int err = 0;
    if (read_exact(src, raw, sizeof raw, &err) != 0) {
        return err ? fail(EXIT_SOURCE, "cannot read 16 bytes from", src, err)
                   : fail(EXIT_SOURCE, "short read (fewer than 16 bytes) from", src, 0);
    }
    int nonzero = 0;
    for (size_t i = 0; i < sizeof raw; i++) {
        nonzero |= (raw[i] != 0);
    }
    if (!nonzero) {
        return fail(EXIT_SOURCE, "source returned all-zero bytes:", src, 0);
    }

    static const char hex[] = "0123456789abcdef";
    char text[BALLAST_BOOT_ID_FILE_BYTES];
    for (size_t i = 0; i < sizeof raw; i++) {
        text[2 * i] = hex[raw[i] >> 4];
        text[2 * i + 1] = hex[raw[i] & 0x0f];
    }
    text[BALLAST_BOOT_ID_HEX_CHARS] = '\n';
    memset(raw, 0, sizeof raw);

    int fd = open(out, O_WRONLY | O_CREAT | O_EXCL, BALLAST_BOOT_ID_FILE_MODE);
    if (fd < 0) {
        /* EEXIST here means a concurrent creator; still never touch its file */
        return fail(EXIT_PUBLISH, "cannot create", out, errno);
    }
    ssize_t n;
    do {
        n = write(fd, text, sizeof text);
    } while (n < 0 && errno == EINTR);
    if (n != (ssize_t)sizeof text) {
        int e = (n < 0) ? errno : EIO;
        close(fd);
        unlink(out);
        return fail(EXIT_PUBLISH, "short or failed write to", out, e);
    }
    if (fchmod(fd, BALLAST_BOOT_ID_FILE_MODE) != 0) {
        int e = errno;
        close(fd);
        unlink(out);
        return fail(EXIT_PUBLISH, "cannot set mode 0444 on", out, e);
    }
    if (close(fd) != 0) {
        int e = errno;
        unlink(out);
        return fail(EXIT_PUBLISH, "close failed for", out, e);
    }
    return EXIT_OK;
}
