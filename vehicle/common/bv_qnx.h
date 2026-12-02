/* bv_qnx: the only place the A8 processes touch the OS (QNX adapter; not built on the host). */
#ifndef BV_QNX_H
#define BV_QNX_H
#include <stddef.h>
#include <stdint.h>
#include "bv_params.h"
#include "bv_shm.h"

int64_t bvq_now_us(void);
/* absolute CLOCK_MONOTONIC sleep; returns early (non-zero) when interrupted and *stop is set */
int bvq_sleep_until_us(int64_t t_us, volatile int *stop);
/* runmask + inherit mask = 1<<cpu, read back; SCHED_FIFO prio, read back. No procmgr_ability() call.
 * Returns 0 when every readback matches; msg gets the readback line either way. */
int bvq_place(int cpu, int prio, char *msg, size_t n);
/* Reads and parses the rendered parameter file; config_sha256 (from its comment line) into sha (65 B). */
int bvq_load_params(const char *path, bv_params *p, char *sha, char *err, size_t errn);
/* Plant: O_CREAT|O_EXCL (0660) create, size, map, bv_region_init (READY last). EEXIST -> refused (stale). */
int bvq_region_create(bv_region **out, uint32_t ring_capacity, char *err, size_t errn);
/* gw, lka, vmode: bounded wait for the name to exist and for READY, then validate. */
int bvq_region_attach(bv_region **out, uint32_t ring_capacity, int64_t timeout_us, char *err, size_t errn);
void bvq_region_unmap(bv_region *r);
void bvq_boot_id(char out[40]);
/* mlockall(MCL_CURRENT|MCL_FUTURE); 0 or errno */
int bvq_lock_memory(void);
void bvq_pretouch(void *p, size_t n);
/* Writes buf to path with O_CREAT|O_EXCL|O_WRONLY 0640; 0 or errno. */
int bvq_write_excl(const char *path, const char *buf, size_t n);
void bvq_install_stop_handler(volatile int *stop);
uint64_t bvq_cycles(void);
uint64_t bvq_cycles_per_sec(void);

#endif
