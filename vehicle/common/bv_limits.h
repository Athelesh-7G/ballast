/* Structural compile-time constants of the A8 harness (not tuning parameters; reasons in
 * docs/VEHICLE_HARNESS.md section 1.2). */
#ifndef BV_LIMITS_H
#define BV_LIMITS_H

#define BV_MAGIC 0x41384856u          /* "VH8A": identifies the region */
#define BV_LAYOUT_VERSION 2u          /* bumped on any layout change (2: A11 mirror_ctl status section appended) */
#define BV_INIT_READY 0x52454459u     /* "READY", stored last with a release store */
#define BV_RING_MAX 256               /* upper bound of the configured ring capacity (region size is fixed) */
#define BV_PEND 512                   /* gw per-cycle attachment table; > 2 * BV_RING_MAX */
#define BV_HIST_MAX 256               /* longest verdict window the state machine can hold (plan uses 200) */
#define BV_SEQ_RETRIES 1000           /* seqlock read attempts before a section is UNAVAILABLE (bounded read) */
#define BV_SEC_WORDS 16               /* payload words (8 B) per seqlock section */
#define BV_SHM_NAME "/ballast_a8_vehicle"
#define BV_CSV_PREFIX "/dev/shmem/ballast_run_"

#endif
