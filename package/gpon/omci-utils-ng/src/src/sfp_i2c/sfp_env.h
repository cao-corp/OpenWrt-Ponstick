/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sfp_env.h — sfp_i2c's U-Boot environment access (SYS). Replaces stock's `popen("fw_printenv %s 2>&-")` reads and
 * `fork()+execlp("fw_setenv", …)` writes (S9, S17) with uenv (fw_env.c-exact) under the same
 * /var/lock/fw_printenv.lock, and adds the §8 / D6–D8 rules:
 *   · a READ returns what stock's fw_printenv+sscanf("%*[^=]=%1024[^\n]") returned for a readable env: absent or EMPTY
 *     -> ENV_ABSENT; the value is cut at the first '\n' and to the 1024-byte fread stock did (1023 - strlen(name));
 *   · an env that CANNOT BE READ (lock not obtained within the wait bound, no/invalid /etc/fw_env.config, an I/O
 *     error, both CRCs bad) -> ENV_UNREADABLE, never "absent" (W488 F1: reading it as absent made `-d yes` load the
 *     built-in defaults, `-g` print nothing and `-s` store the default image over the unit's). Logged once per
 *     episode. Stock's fw_printenv BLOCKS on the lock (flock without LOCK_NB); ours waits up to env_lock_wait_ms
 *     (ENV_LOCK_WAIT_CLI_MS for the verbs and the daemon's start-up, ENV_LOCK_WAIT_LOOP_MS inside the daemon loop);
 *   · a WRITE is one batched, locked read-modify-write per call, only when some value really changes (S1/S4: an
 *     unchanged value or the delete of an absent key costs nothing), with the credential guard, a tripwire (every other
 *     variable, incl. goi_config, must be byte-identical afterwards) and the MTD guard — omng_env.h's write sequence
 *     (omng_uenv_write), ONE copy with config_onu's since W1363; env_update adds a per-key "the stored value
 *     is equivalent" callback evaluated under the SAME lock and the SAME read (the masked image compare: one env
 *     load per save instead of two — W488 F9), which may also hand back the value to write (W862);
 *   · every write and every refusal is counted in /var/run/omci-ng/sfp_i2c.env (published in the status file) and
 *     logged to syslog (never a value that could be a secret): `refused` = nothing written and the flash untouched (every
 *     step of the sequence that refuses, an env that cannot be read), `failures` = a write that failed after it touched
 *     the flash — omng_env.h's ONE classification (omng_uenv_wr_outcome, W1368).
 * THE SINGLE MTD SWITCH: SFP_I2C_MTD_WRITE (set in src/sfp_i2c/tool.mk only). 1 = the drop-in may erase/write the
 * env when /etc/fw_env.config names an MTD character device AND this process runs as exactly /usr/sbin/omng (or that path
 * "(deleted)" after an in-place upgrade) AND /proc/mtd calls that mtdN "uboot_env" — src/common/omng_env.h's ONE guard,
 * shared with config_onu (r626 D4); 0 = a char-device env is never written (sandbox and test builds). A file-backed env
 * (tests) is always writable. The env images are mapped only while a read or write needs them (env_invalidate unmaps). */
#ifndef SFP_ENV_H
#define SFP_ENV_H

#include "base/base.h"

#ifndef SFP_I2C_MTD_WRITE
#error "SFP_I2C_MTD_WRITE is the single MTD-write switch; set it (0 or 1) in src/sfp_i2c/tool.mk"
#endif

#define ENV_V 1100                  /* value buffers: the 906/909-char images + slack; stock's fread was 1024 */

/*@ Lock-wait bounds (W488 F1). Stock's fw_printenv/fw_setenv block on the lock without limit. A holder is another
 * fw_printenv (a 2 x 64 KiB read) or fw_setenv/uenv writer (read + one 64 KiB NOR sector erase + program: ~1-3 s,
 * INFERENCE from the S25FL129P datasheet class). 60 s covers a queue of >= 20 such writers at boot; a holder older than
 * that is stuck (stopped or hung), where stock would hang the boot at S62 or onu.sh's `-g` for ever — we fail with a
 * log line and rc 1 instead. Inside the daemon loop a wait stalls the DDM pass, so the loop uses 10 s and retries the
 * save later (the save stays pending). */
#define ENV_LOCK_WAIT_CLI_MS 60000u
#define ENV_LOCK_WAIT_LOOP_MS 10000u
void env_lock_wait_ms(u32 ms);

#define ENV_ABSENT (-1)
#define ENV_UNREADABLE (-2)
/* 0 = found (value in out), ENV_ABSENT = missing or empty (stock fn_4032cc's "not found"), ENV_UNREADABLE */
int env_get(const char *name, char *out, u32 cap);
/* the error of the last failed env read (negative errno, -ETIMEDOUT for the lock), 0 if the last read worked */
int env_read_error(void);

#define ENV_EUNREADABLE (-10000)   /* env_set/env_update: the env could not be read, nothing was written */
/* Batched fw_setenv: values[i] "" deletes. 0 = done (written or nothing to do), < 0 = refused/failed (logged),
 * ENV_EUNREADABLE when the env could not be read. *written (may be NULL) = whether the flash/file was written.
 * `why` names the caller in the log line. */
int env_set(const char *const *names, const char *const *values, u32 n, const char *why, bool *written);
/*@ env_set + `same(i, stored, ctx, &value)`: called under the lock for each key i that is present; true = the stored value
 * is equivalent to values[i], so key i is dropped from the batch (no write at all when every key is dropped). false = key i
 * is written; the callback may then point *value (= values[i] on entry) at the value to write instead, built from the
 * stored one it was handed (W862: the A2 image keeps its stored volatile bytes) — owned by ctx, valid until env_update
 * returns. */
typedef bool (*env_same_fn)(u32 i, const char *stored, void *ctx, const char **value);
int env_update(const char *const *names, const char *const *values, u32 n, const char *why, bool *written,
	       env_same_fn same, void *ctx);
/*@ Count a write that policy refused (D6: host asc0/preboot, D8) — for the status file. */
void env_count_refused(const char *key);
/* Drop the cached snapshot (after another process may have written). */
void env_invalidate(void);

struct env_stats { u32 writes, refused, failures; char last_key[32]; u32 last_at; };
void env_stats_read(struct env_stats *st);

#endif
