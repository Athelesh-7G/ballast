/* tl_logic: pure logic of ballast-telemetry (A10 Task 5; P-A10-1; plan §4A.6). No OS calls; host-tested
 * (tests/vehicle/test_telemetry.c). The ring reading (private cursors, lap detection, torn records) is bv_tring. */
#ifndef TL_LOGIC_H
#define TL_LOGIC_H
#include <stddef.h>
#include <stdint.h>
#include "../common/bv_tring.h"

typedef struct {
    const char *host;          /* host-only address of the receiver (required) */
    int port, cpu, prio;       /* cpu required (never 0, 1 or 3); prio default 10 */
    const char *txid, *candidate_version, *placement_cpu;   /* default "none" (supplied by the supervisor from step D) */
    int64_t duration_s, poll_us, drops_interval_ms, backoff_min_ms, backoff_max_ms;
    size_t queue_bytes;
} tl_cfg;

/* --host A --port P --cpu N [--prio 10] [--txid X] [--candidate-version V] [--placement-cpu C] --duration-s S
 * [--poll-us 2000] [--drops-interval-ms 1000] [--backoff-min-ms 100] [--backoff-max-ms 5000] [--queue-bytes 1048576].
 * Values of txid/candidate-version/placement-cpu: [A-Za-z0-9._-]{1,40}. 0 ok, -1 with a message. */
int tl_parse_args(int argc, char **argv, tl_cfg *c, char *err, size_t errlen);
/* Telemetry never runs on CPU 0, 1 or 3 (plan §5.2: system, lka_steer, mirror_ctl). */
int tl_cpu_allowed(int cpu);

typedef struct {
    const char *src, *boot_id, *run_id, *txid, *candidate_version, *placement_cpu;
} tl_ctx;
/* One record as one JSON line ("\n"-terminated) in buf; returns the length or -1 if it does not fit. Every record
 * carries src, kind, boot_id, ts_monotonic_us, txid, candidate_version, placement_cpu, run_id and the ring index. */
int tl_frame_fn(char *buf, size_t n, const tl_ctx *x, uint64_t index, const bv_tele_fn *r);
int tl_frame_gw(char *buf, size_t n, const tl_ctx *x, uint64_t index, const bv_tele_gw *r, int part); /* part 0 verdict, 1 actuator */
int tl_frame_plant(char *buf, size_t n, const tl_ctx *x, uint64_t index, const bv_tele_plant *r);

/* Drop counters of one source (private cursor + sender queue). */
typedef struct { const char *src; uint64_t emitted, dropped, lapped_events, torn, queue_drops, attached, header_errors; } tl_srcstat;
/* Validate a freshly mapped ring and set up the private cursor. 0: attached (st->attached = 1); 1: not ready yet (magic
 * still 0: the producer has not finished initialising; not counted); < 0: the bv_tring_check code, counted in
 * st->header_errors, no cursor set. Loads only. */
int tl_attach(const void *map, size_t bytes, bv_tcursor *c, tl_srcstat *st);
int tl_frame_drops(char *buf, size_t n, const tl_ctx *x, int64_t ts_us, const tl_srcstat *s, int ns, uint64_t reconnects, uint64_t queue_drops_total);

/* Bounded byte queue (no allocation after init): whole lines only; a line that does not fit is dropped (returns -1). */
typedef struct { char *buf; size_t cap, head, len; uint64_t dropped_lines, dropped_bytes; } tl_queue;
void tl_queue_init(tl_queue *q, char *buf, size_t cap);
int tl_queue_push(tl_queue *q, const char *line, size_t n);
/* Contiguous bytes ready to send from the front (may be shorter than len when the data wraps). */
const char *tl_queue_front(const tl_queue *q, size_t *n);
void tl_queue_consume(tl_queue *q, size_t n);

/* Capped exponential backoff: next = min(max, 2 * cur), cur 0 -> min. */
int64_t tl_backoff_next(int64_t cur_ms, int64_t min_ms, int64_t max_ms);

/* ---- vehicle_mode record (A12 Task 2; P-A11-1 option (b), ACCEPTED) ----
 * ballast-telemetry maps the harness region read-only and polls the plant section (section 3, writer vehicle_plant).
 * When it reads a mode_seq it has not seen, it emits one "vehicle_mode" record. The region is never written. */
#include "../common/bv_shm.h"
enum { TL_MODE_ABSENT = -1 };
/* Reads the plant section of a mapped harness region with loads only. The header is checked with
 * bv_region_validate against the region's own ring capacity (telemetry does not load the harness params).
 * Returns BV_READ_OK (*out, *gen set), BV_READ_INVALID (never written), BV_READ_UNAVAILABLE (writer mid-write
 * for BV_SEQ_RETRIES attempts), or TL_MODE_ABSENT (region NULL, wrong size, not ready, or a bad header). */
int tl_mode_read(const void *region, size_t size, bv_plant_state *out, uint64_t *gen);
/* Mode watcher: emits on the first OK read and then once per new mode_seq; counts every other outcome. */
typedef struct { int have; int64_t last_seq; uint64_t emitted, unchanged, unavailable, invalid, absent; } tl_modew;
void tl_modew_init(tl_modew *w);
/* read_rc is a tl_mode_read result; st is read only when read_rc == BV_READ_OK. Returns 1 when a record must be
 * emitted for st (at most one per call), else 0. */
int tl_modew_step(tl_modew *w, int read_rc, const bv_plant_state *st);
/* {"src":"mode","kind":"vehicle_mode",<common fields>,"mode":"DRIVE","mode_seq":N,"plant_ts_us":T,"observed_us":O}
 * ts_monotonic_us = plant_ts_us (the plant's publication time); observed_us = when telemetry read it. */
int tl_frame_mode(char *buf, size_t n, const tl_ctx *x, uint64_t index, int64_t observed_us, const bv_plant_state *st);

#endif
