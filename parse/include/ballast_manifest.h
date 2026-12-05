/* parse/include/ballast_manifest.h: the manifest parser (docs/MANIFEST_FORMAT.md, rules M-1 … M-23).
 *
 * Pure C11 (M-1): no allocation, I/O, global mutable state or floating point; bounded recursion (depth 3); O(len).
 * Fail closed: anything docs/MANIFEST_FORMAT.md does not allow is an error code plus the byte offset. */
#ifndef BALLAST_MANIFEST_H
#define BALLAST_MANIFEST_H

#include <stddef.h>
#include <stdint.h>

#include "ballast_core.h"

#define MF_INPUT_MAX 4096u /* M-3 */
#define MF_DEPTH_MAX 3u    /* M-7 */
#define MF_STR_MAX 127u    /* M-8 */
#define MF_ARRAY_MAX 4u    /* M-10 */
#define MF_PRIORITY_CAP_MAX 60u
#define MF_RUN_AS 10u

/* error codes (§8); the numeric values are stable (the differential script reads them) */
enum mf_err {
    MF_OK = 0,
    MF_E_EMPTY, MF_E_TOO_LONG,                                               /* M-3 */
    MF_E_NON_ASCII, MF_E_CTRL,                                               /* M-4 */
    MF_E_SYNTAX, MF_E_LITERAL, MF_E_NUM, MF_E_ESCAPE, MF_E_TRAILING,         /* M-5, M-6 */
    MF_E_DEPTH, MF_E_TYPE,                                                   /* M-7, M-13 */
    MF_E_STR_LONG, MF_E_NUM_RANGE, MF_E_ARRAY_LONG,                          /* M-8 … M-10 */
    MF_E_DUP_KEY, MF_E_UNKNOWN_KEY, MF_E_MISSING_KEY,                        /* M-11, M-12 */
    MF_E_RANGE, MF_E_EMPTY_STR, MF_E_PATH, MF_E_RECHECK, MF_E_MODE, MF_E_CPU, /* M-14 … M-17, M-20 */
    MF_E_RUN_AS, MF_E_PACKAGE, MF_E_MIGRATION,                               /* M-18, M-19, M-21 */
    MF_E_ID, MF_E_ARG,                                                       /* M-22, NULL argument */
    MF_E_COUNT
};

typedef char mf_str_t[MF_STR_MAX + 1];

/* M-22: every field of plan §3.4; strings NUL-terminated */
typedef struct {
    mf_str_t update_id, service;
    mf_str_t version_from, version_to;
    mf_str_t pkg_file, pkg_sha256, image_ref;
    mf_str_t ecu_id, arch, qnx, baseline;
    mf_str_t running_version;
    uint32_t mode_mask;    /* PARKED -> 2, DRIVE -> 4 (SPEC §3.1) */
    uint32_t cpu_affinity; /* the one CPU number (M-17) */
    uint32_t priority_cap, run_as_user, run_as_group;
    uint32_t port;
    mf_str_t path;
    uint32_t probe_timeout_ms, readiness_timeout_s;
    uint32_t window_ms, precondition_timeout_s;
    uint32_t recheck_mask; /* START -> 1, PROMOTE -> 2 (SPEC §3.3) */
    uint32_t hold_down_s, rollback_window_s, evidence_timeout_s, watch_evidence_timeout_s;
} mf_manifest_t;

/* M-22: one (string, numeric id) pair of the caller's id table */
typedef struct {
    const char *str;
    uint32_t id;
} mf_id_t;

/* Parse buf[0 … len-1]. MF_OK and *out filled, or an error code with *err_off = the byte offset and *out zeroed.
 * allowed_cpu_mask: the allowed candidate CPU set (M-2). err_off may be NULL. */
int mf_parse(const uint8_t *buf, size_t len, uint32_t allowed_cpu_mask, mf_manifest_t *out, size_t *err_off);

/* M-23: re-validate an accepted manifest against M-14 … M-21 (and the string rules), without the text. */
int mf_recheck(const mf_manifest_t *m, uint32_t allowed_cpu_mask);

/* M-22: convert to the core's manifest; ids are looked up in ids[0 … n_ids-1]; MF_E_ID if one is missing.
 * *out is zeroed on error. */
int mf_to_core(const mf_manifest_t *m, const mf_id_t *ids, size_t n_ids, core_manifest_t *out);

/* "MF_OK", "MF_E_SYNTAX", … and the §8 class ("accept", "SIZE", "ENCODING", …); "?" if out of range */
const char *mf_err_name(int err);
const char *mf_err_class(int err);

#endif
