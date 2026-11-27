/* ballast_boot_id.h: on-target boot identifier format (plan §7.1). Format constants only.
 *
 * The boot ID is a random 128-bit value created once per kernel boot by
 * ballast_bootid_init (post_start, before ham) at a RAM-only path. File content:
 * exactly 32 lowercase hex characters followed by one '\n' (33 bytes), mode 0444.
 * /dev/shmem does not implement rename(2) on QNX 8.0 (ENOSYS, measured in A4), so the
 * file is published with O_CREAT|O_EXCL and one full write; readers must validate
 * the whole format and treat anything else as "no boot ID" (i.e. a new boot).
 */
#ifndef BALLAST_BOOT_ID_H
#define BALLAST_BOOT_ID_H

#define BALLAST_BOOT_ID_DEFAULT_PATH "/dev/shmem/ballast_boot_id"
#define BALLAST_BOOT_ID_RAW_BYTES 16  /* 128 bits */
#define BALLAST_BOOT_ID_HEX_CHARS 32  /* 2 lowercase hex chars per byte */
#define BALLAST_BOOT_ID_FILE_BYTES 33 /* hex chars + one trailing '\n' */
#define BALLAST_BOOT_ID_FILE_MODE 0444

#endif /* BALLAST_BOOT_ID_H */
