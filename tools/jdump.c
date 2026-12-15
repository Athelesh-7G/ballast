/* tools/jdump.c: print a Ballast journal as text with the existing journal reader (parse/, docs/JOURNAL_FORMAT.md).
 * Host tool for tools/journal-replay-check.py (PROMPT 30, E3); reads one file, writes stdout:
 *   HDR seq=<n> policy=<p> nfn=<n> digest=<hex16> ts=<us>
 *   REC seq=<n> tx=<t> rec=<r> type=<T> name=<N> reason=<R> state=<S> aid=<a> ts=<us>
 *   END status=<reader status> err=<err> nrec=<n> valid_len=<n> tail_len=<n>
 *   RECOVERY has_tx=.. txid=.. last_rec=.. has_rollback=.. rollback_reason=.. has_terminal=.. terminal_name=..
 * Usage: jdump FILE. Exit 0 when the file was read (whatever its status), 2 on usage or I/O error. */
#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ballast_core.h"
#include "ballast_journal.h"

static uint8_t BUF[1u << 22];

int main(int argc, char **argv)
{
    FILE *f;
    size_t n;
    j_reader_t r;
    j_record_t rec;
    j_recovery_t rv;
    uint8_t boot[J_BOOT_ID_LEN] = {0};
    if (argc != 2 || !(f = fopen(argv[1], "rb"))) {
        fprintf(stderr, "usage: jdump FILE\n");
        return 2;
    }
    n = fread(BUF, 1, sizeof BUF, f);
    fclose(f);
    j_reader_init(&r, BUF, n);
    while (j_reader_next(&r, &rec)) {
        if (rec.kind == J_KIND_HEADER)
            printf("HDR seq=%u policy=%u nfn=%u digest=%016" PRIx64 " ts=%" PRId64 "\n", rec.seq, rec.hdr.policy_mode,
                   rec.hdr.nfn, rec.hdr.config_digest, rec.ts_us);
        else
            printf("REC seq=%u tx=%u rec=%u type=%u name=%u reason=%u state=%s aid=%u ts=%" PRId64 "\n", rec.seq, rec.txid,
                   rec.j.rec, rec.j.type, rec.j.name, rec.j.reason, core_state_name(rec.state), rec.j.aid, rec.ts_us);
    }
    printf("END status=%s err=%s nrec=%u valid_len=%zu tail_len=%zu\n", j_status_name((int)r.status), j_err_name((int)r.err),
           r.nrec, r.off, r.tail_len);
    if (j_recovery_input(BUF, n, boot, &rv) == J_OK)
        printf("RECOVERY has_tx=%u txid=%u last_state=%s last_rec=%u has_rollback=%u rollback_reason=%u has_terminal=%u "
               "terminal_name=%u\n",
               rv.has_tx, rv.txid, core_state_name(rv.last_state), rv.last_rec, rv.has_rollback, rv.rollback_reason,
               rv.has_terminal, rv.terminal_name);
    return 0;
}
