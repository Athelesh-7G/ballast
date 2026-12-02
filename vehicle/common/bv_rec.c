#include "bv_rec.h"

#include <stdio.h>
#include <string.h>

#include "bv_gw.h"
#include "bv_params.h"
#include "bv_shm.h"

void bv_rec_init(bv_rec *r, void *base, size_t row_size, size_t cap) {
    r->base = base;
    r->row_size = row_size;
    r->cap = cap;
    r->n = 0;
    r->drops = 0;
}

void *bv_rec_next(bv_rec *r) {
    if (r->n >= r->cap) { r->drops++; return NULL; }
    void *p = (char *)r->base + r->n * r->row_size;
    r->n++;
    return p;
}

void *bv_rec_at(const bv_rec *r, size_t i) { return i < r->n ? (char *)r->base + i * r->row_size : NULL; }
int bv_rec_complete(const bv_rec *r) { return r->drops == 0; }

int64_t bv_rec_rows_needed(int64_t duration_us, int64_t period_us, int64_t extra_rows) {
    return (duration_us + period_us - 1) / period_us + extra_rows;
}

int bv_rec_check_capacity(int64_t cap, int64_t needed) { return cap >= needed ? 0 : -1; }

/* Column order = the A8 prompt's list first, then the documented extras. */
const char BV_LKA_CSV_HEADER[] =
    "run_id,boot_id,ts_us,cycle,release_us,compute_us,cmd_seq,visible_us,inactive,stale_plant,post_publish_us,cmd_lost,"
    "delta_lka,plant_age_us,ring_full,injected\n";
const char BV_GW_CSV_HEADER[] =
    "run_id,boot_id,ts_us,cycle,cmd_seq,visible_us,e2e_us,rx_delay_us,fresh,late,warn,discarded,dup_ignored,gw_late_handling,"
    "fn_state,applied_delta,handler_cycles,ring_depth,race_discarded,dec_rejected,malformed\n";
const char BV_PLANT_CSV_HEADER[] =
    "run_id,boot_id,ts_us,plant_age_ms,plant_lag,lag_ms,e_y,e_psi,s,delta_applied,tlc_ms,mode,plant_ts_us,substeps,e_y_dot,v,"
    "act_read,mode_read\n";

static int fit(int k, size_t n) { return (k < 0 || (size_t)k >= n) ? -1 : k; }

int bv_csv_lka(char *buf, size_t n, const char *run_id, const char *boot_id, const bv_lka_row *r) {
    int k = snprintf(buf, n, "%s,%s,%lld,%lld,%lld,%lld,%u,%lld,%d,%d,%lld,%lld,%.9g,%lld,%d,%d\n", run_id, boot_id, (long long)r->ts_us,
                     (long long)r->cycle, (long long)r->release_us, (long long)r->compute_us, (unsigned)r->cmd_seq, (long long)r->visible_us,
                     (r->flags & BV_CMDF_INACTIVE) ? 1 : 0, (r->flags & BV_CMDF_STALE_PLANT) ? 1 : 0, (long long)r->post_publish_us,
                     (long long)r->cmd_lost, r->delta, (long long)r->plant_age_us, (int)r->ring_full, (int)r->injected);
    return fit(k, n);
}

int bv_csv_gw(char *buf, size_t n, const char *run_id, const char *boot_id, const bv_gw_row *r) {
    int k = snprintf(buf, n, "%s,%s,%lld,%lld,%u,%lld,%lld,%lld,%d,%d,%d,%lld,%lld,%d,%s,%.9g,%llu,%lld,%lld,%lld,%lld\n", run_id,
                     boot_id, (long long)r->ts_us, (long long)r->cycle, (unsigned)r->cmd_seq, (long long)r->visible_us, (long long)r->e2e_us,
                     (long long)r->rx_delay_us, (int)r->fresh, (int)r->late, (int)r->warn, (long long)r->discarded,
                     (long long)r->dup_ignored, (int)r->gw_late_handling, bv_state_name(r->fn_state), r->applied_delta,
                     (unsigned long long)r->handler_cycles, (long long)r->ring_depth, (long long)r->race_discarded,
                     (long long)r->dec_rejected, (long long)r->malformed);
    return fit(k, n);
}

int bv_csv_plant(char *buf, size_t n, const char *run_id, const char *boot_id, double tlc_ms, const bv_plant_row *r) {
    int k = snprintf(buf, n, "%s,%s,%lld,%.3f,%d,%.3f,%.9g,%.9g,%.6f,%.9g,%.3f,%s,%lld,%lld,%.9g,%.3f,%d,%d\n", run_id, boot_id,
                     (long long)r->ts_us, (double)(r->ts_us - r->plant_ts_us) / 1000.0, (int)r->plant_lag, (double)r->lag_us / 1000.0,
                     r->e_y, r->e_psi, r->s, r->delta_applied, tlc_ms, r->mode == BV_MODE_PARKED ? "PARKED" : "DRIVE",
                     (long long)r->plant_ts_us, (long long)r->substeps, r->e_y_dot, r->v, (int)r->act_read, (int)r->mode_read);
    return fit(k, n);
}

int bv_run_id_valid(const char *s) {
    size_t n = strlen(s);
    if (n < 1 || n > 40) return -1;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return -1;
    }
    return 0;
}

void bv_boot_id_from(const char *content, size_t len, char *out) {
    if (len == 33 && content[32] == '\n') len = 32;
    if (len == 32) {
        for (size_t i = 0; i < 32; i++) {
            char c = content[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) goto none;
        }
        memcpy(out, content, 32);
        out[32] = 0;
        return;
    }
none:
    strcpy(out, "NONE");
}
