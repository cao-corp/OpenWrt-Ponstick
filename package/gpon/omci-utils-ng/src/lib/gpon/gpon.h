/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gpon.h — the slice of the GPON driver ioctl ABI the utilities need, for /dev/onu0 and /dev/optic0.
 *
 * SOURCE (attribution): our port's own 7.5.1-ABI headers in
 *   openwrt-build/openwrt/build_dir/target-mips_24kc_musl/linux-lantiq_falcon/gpon_onu_drv-4.5.0/src/include/
 *     drv_onu_common_interface.h  (struct fio_exchange, ONU_MAGIC 1, FIO_ONU_CLI, ONU_IO_BUF_SIZE 10600,
 *                                  struct onu_version_string incl. the 7.5.1 device_type field)
 *     drv_onu_event_interface.h   (ONU_EVENT_MAGIC 2, FIO_ONU_EVENT_FIFO/ENABLE_SET/GET, event ids incl. 18 and 21,
 *                                  struct onu_fifo_header, ONU_IOCTL_TRACE_MAX_SIZE_BYTE 1024)
 *     drv_onu_ploam_interface.h   (enum ploam_state, struct ploam_state_data_get)
 *   .../src/drv_onu_abi751_tables.c (the 7.5.1 literal ids: FIO_ONU_VERSION_GET 0x41e00104 size 480,
 *                                  FIO_PLOAM_STATE_GET 0x400c0604 size 12)
 *   .../gpon_optic_drv-4.5.0/src/include/drv_optic_interface.h (struct optic_exchange == fio_exchange,
 *                                  OPTIC_MAGIC 200, FIO_OPTIC_CLI MIPS_IO(200,100), OPTIC_IO_BUF_SIZE 5120)
 * © Lantiq/Intel (BSD/GPL dual licence per those headers); re-expressed here as plain constants, no code copied.
 * DISPATCH FACTS that shape the helpers (DATA: drv_onu_linux.c onu_ioctl, drv_optic_linux.c):
 *   · every call passes a 12-byte exchange {int error; u32 length; void *p_data}; the kernel copies it back;
 *   · the CLI arm copies `length + 1` bytes IN (so the command's NUL must be at [length]) and copies the reply
 *     (<= BUF-1 bytes + NUL) OUT OVER THE SAME p_data buffer -> the buffer must be >= the driver's BUF size;
 *     a command of length >= BUF-1 is IGNORED by the driver WITHOUT touching error/length (the caller would read
 *     its own command back as a "reply") — gpon_cli refuses such a command itself;
 *   · the event FIFO arm copies the WHOLE element (header + payload, up to 8 + 1024 bytes for an ioctl-trace
 *     event) regardless of `length` -> the caller's buffer must be >= GPON_ONU_EVENT_MAX;
 *   · the event FIFO is PER OPEN FILE: a monitor's own fd never steals omcid's events;
 *   · the device supports poll() (POLLIN = event FIFO non-empty).
 * The buffer sizes equal the oracle's guards (OPTIC 5120: `sltiu 0x1400`, AUDIT_FIX_LOG) — we allocate 16 KiB for
 * both CLI replies anyway, so a larger stock buffer can never overrun ours.
 */
#ifndef LIB_GPON_H
#define LIB_GPON_H

#include "base/base.h"

struct gpon_exchange { s32 error; u32 length; void *p_data; } __attribute__((packed));
_Static_assert(sizeof(void *) != 4 || sizeof(struct gpon_exchange) == 12, "fio_exchange is 12 bytes");   /* (host tests: 64-bit) */

#define GPON_ONU_DEV "/dev/onu0"
#define GPON_OPTIC_DEV "/dev/optic0"
#define GPON_ONU_IO_BUF_SIZE 10600
#define GPON_OPTIC_IO_BUF_SIZE 5120
#define GPON_CLI_BUF 16384                      /* what the helpers require of a reply buffer */

#define GPON_FIO_ONU_CLI MIPS_IO(1, 255)               /* 0x200001ff */
#define GPON_FIO_OPTIC_CLI MIPS_IO(200, 100)           /* 0x2000c864 */
#define GPON_FIO_ONU_VERSION_GET 0x41e00104u         /* 7.5.1 literal, size_out 480 */
#define GPON_FIO_PLOAM_STATE_GET 0x400c0604u         /* 7.5.1 literal, size_out 12 */
#define GPON_FIO_ONU_EVENT_FIFO MIPS_IOR(2, 200, 8)
#define GPON_FIO_ONU_EVENT_ENABLE_SET MIPS_IOW(2, 201, 4)
#define GPON_FIO_ONU_EVENT_ENABLE_GET MIPS_IOR(2, 202, 4)

/* event ids (drv_onu_event_interface.h) */
enum {
	GPON_ONU_EVENT_HARDWARE = 0, GPON_ONU_EVENT_PLOAM_DS = 1, GPON_ONU_EVENT_PLOAM_US = 2, GPON_ONU_EVENT_STATE_CHANGE = 3,
	GPON_ONU_EVENT_OMCI_RECEIVE = 4, GPON_ONU_EVENT_GTC_TCA = 5, GPON_ONU_EVENT_GPE_TCA = 6, GPON_ONU_EVENT_LAN_TCA = 7,
	GPON_ONU_EVENT_GTC_STATUS_CHANGE = 8, GPON_ONU_EVENT_SCE_BP_REACHED = 9, GPON_ONU_EVENT_BWMAP_TRACE = 10,
	GPON_ONU_EVENT_OMCI_SENT = 11, GPON_ONU_EVENT_IOCTL_TRACE = 12, GPON_ONU_EVENT_LINK_STATE_CHANGE = 13,
	GPON_ONU_EVENT_15MIN_INTERVAL_END = 14, GPON_ONU_EVENT_EXCEPTION_PACKET = 15, GPON_ONU_EVENT_BRIDGE_TCA = 16,
	GPON_ONU_EVENT_BRIDGE_PORT_TCA = 17, GPON_ONU_EVENT_ALARM = 18, GPON_ONU_EVENT_LOOP_DETECTED = 21,
};
struct gpon_onu_fifo_header { u32 id, len; } __attribute__((packed));
#define GPON_ONU_EVENT_MAX (8 + 1024)
#define GPON_ONU_EVENT_BUF 2048
_Static_assert(GPON_ONU_EVENT_BUF >= GPON_ONU_EVENT_MAX, "an event buffer holds the largest element the driver copies");

struct gpon_ploam_state { u32 curr_state, previous_state, elapsed_msec; } __attribute__((packed));  /* O0..O7 = 0..7 */
struct gpon_onu_version { char onu_version[80], fw_version[80], cop_version[80], sce_interface_version[80],
			 chip_id[80], device_type[80]; } __attribute__((packed));
_Static_assert(sizeof(struct gpon_onu_version) == 480, "7.5.1 onu_version_string is 480 bytes");

/*@ ---- the CLI text (PURE, cli_join.c; host and MIPS) ----
 * What `onu <words>` / `optic <words>` send, the vendor CLIs' argument join (onu main's join @0x400dc6, optic optctl_cli
 * @0x402010): every word followed by ONE space, the last included; a word is kept only while the running total (every word's
 * length + 1, kept or not) stays below the bound — the first word past it is dropped and every later one with it. No word at
 * all is "help" (no space). ONE implementation for the two CLI front ends and for config_onu boot's in-process driver words
 * (W917, #658 F-Q: until then onu_cli.c build_cmd, optic_cli.c optctl_cli and cb_pure.c word_n each had a copy).
 * The bounds: onu's is the vendor's (DATA @0x400dc6); optic's is OURS — #CLONE-DELTA(optic argv bound), optic_cli.c: the
 * vendor's optctl_cli strcats with no length check (W792 §4.3), we stop at its reply buffer. */
#define GPON_ONU_CLI_DROP   (GPON_ONU_IO_BUF_SIZE - 1u)          /* 10599 */
#define GPON_OPTIC_CLI_DROP (GPON_OPTIC_IO_BUF_SIZE - 1u)        /* 5119 */
struct gpon_join {
	char *buf;
	u32 cap, bound;
	u32 len;                /* bytes kept (the trailing space included); buf[len] == 0 */
	u32 total;              /* the running total the bound is tested on */
	u32 words;              /* words given, kept or not */
};
/* bound is clamped to cap - 1 (the NUL); cap >= 5 ("help") */
void gpon_join_init(struct gpon_join *j, char *buf, u32 cap, u32 bound);
void gpon_join_word(struct gpon_join *j, const char *w, u32 n);
/* the CLI front ends' whole command: n words (n <= 0: "help"); returns the length sent (strlen of buf) */
u32 gpon_cli_args(char *buf, u32 cap, u32 bound, int n, char *const *words);
/*@ the PLOAM state in mod_onu's /proc/driver/onu/status text ("current state = N"): N (0..255), -1 when absent or unparsable
 * (mgmt_probe's and us_grant's reader — W1355, TASKS #792 X6: it was one body twice) */
int gpon_onu_status_state(const char *text);

#if defined(__mips__)
enum gpon_dev { GPON_ONU, GPON_OPTIC };
/* Open /dev/onu0 or /dev/optic0 (O_RDWR|O_CLOEXEC). */
int gpon_open(enum gpon_dev d);
/* One CLI command, exactly what `onu <cmd>` / `optic <cmd>` send (a text line: "ploamsg", "onurg 32 0xBDC00108").
 * reply must be >= GPON_CLI_BUF bytes; the reply is NUL-terminated with trailing CR/LF stripped.
 * Returns the reply length, -E2BIG (command too long for the driver), -EIO (driver error / not found),
 * or the ioctl's -errno. ⚠ Same safety rules as the vendor tools: a setter verb is a WRITE. */
long gpon_cli(int fd, enum gpon_dev d, const char *cmd, char *reply, u32 cap);
/* Typed calls (7.5.1 ids). Return the driver's error code (0 = OK) or -errno. */
int gpon_onu_ploam_state(int fd, struct gpon_ploam_state *st);
int gpon_onu_event_enable(int fd, u32 mask);          /* bit (1 << GPON_ONU_EVENT_x) */
int gpon_onu_event_mask(int fd, u32 *mask);
/* Read one event (non-blocking). buf >= GPON_ONU_EVENT_BUF. Returns the element length (>= 8), 0 if the FIFO is
 * empty, or -errno. *overflow set if the driver reports lost events. */
long gpon_onu_event_read(int fd, void *buf, u32 cap, bool *overflow);
#endif

#endif
