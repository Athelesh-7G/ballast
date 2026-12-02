/* bv_rec: preallocated per-run records and their CSV form (pure C11; the caller owns the memory and the
 * I/O). docs/VEHICLE_HARNESS.md section 7. */
#ifndef BV_REC_H
#define BV_REC_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    void *base;
    size_t row_size, cap, n;
    uint64_t drops; /* rows not recorded after the array filled; > 0 marks the run INCOMPLETE */
} bv_rec;

void bv_rec_init(bv_rec *r, void *base, size_t row_size, size_t cap);
/* Next free row, or NULL on overflow (recording stops; drops is counted). Never allocates. */
void *bv_rec_next(bv_rec *r);
void *bv_rec_at(const bv_rec *r, size_t i);
int bv_rec_complete(const bv_rec *r);
/* Rows needed for a run of duration_us at one row per period_us, plus extra rows. */
int64_t bv_rec_rows_needed(int64_t duration_us, int64_t period_us, int64_t extra_rows);
/* 0 when cap >= needed, else -1 (the process refuses to start). */
int bv_rec_check_capacity(int64_t cap, int64_t needed);

typedef struct {
    int64_t ts_us, cycle, release_us, compute_us;
    uint32_t cmd_seq, flags;
    int64_t visible_us, post_publish_us, cmd_lost, plant_age_us;
    double delta;
    int32_t ring_full, injected;
} bv_lka_row;

typedef struct {
    int64_t ts_us, cycle;
    uint32_t cmd_seq;
    int32_t fresh, late, warn, gw_late_handling, fn_state;
    int64_t visible_us, e2e_us, rx_delay_us;
    int64_t discarded, dup_ignored, dec_rejected, race_discarded, malformed;
    double applied_delta;
    uint64_t handler_cycles;
    int64_t ring_depth;
} bv_gw_row;

typedef struct {
    int64_t ts_us, plant_ts_us;
    double e_y, e_psi, s, delta_applied, e_y_dot, v;
    int32_t plant_lag, mode;
    int64_t lag_us, substeps;
    int32_t act_read, mode_read; /* bv_sec_read results */
} bv_plant_row;

extern const char BV_LKA_CSV_HEADER[];
extern const char BV_GW_CSV_HEADER[];
extern const char BV_PLANT_CSV_HEADER[];

/* Each writes one CSV line (with '\n') into buf; returns its length, or -1 if it does not fit. */
int bv_csv_lka(char *buf, size_t n, const char *run_id, const char *boot_id, const bv_lka_row *r);
int bv_csv_gw(char *buf, size_t n, const char *run_id, const char *boot_id, const bv_gw_row *r);
int bv_csv_plant(char *buf, size_t n, const char *run_id, const char *boot_id, double tlc_ms, const bv_plant_row *r);

/* run_id: 1..40 chars of [A-Za-z0-9_-]. 0 if valid. */
int bv_run_id_valid(const char *s);
/* boot_id file content: 32 lowercase hex + optional '\n'. Writes the id or "NONE" into out (>= 33 bytes). */
void bv_boot_id_from(const char *content, size_t len, char *out);

#endif
