/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_chipw.c — writing the board's own SFP EEPROM chip at A0h: the steps that touch files and the driver (sfp_chip.h holds the
 * pure parts and says what the driver admits). SYS.
 *
 * WHO WRITES. The EEPROM monitor, on an sfp_eeprom commit (its SIGHUP, a0v_live): when the engine's A0h bank is off — the
 * board's own chip answers the router — the configured a0_* fields go into that chip instead of the emulated A0h, and only
 * while sfp_eeprom.default.chip_write is 1. `sfp_i2c --chip-test` is a tester's check of the write path (byte 255 inverted,
 * read back, put back, read back).
 *
 * THE ORDER OF ONE WRITE. (1) the chip's first content is kept once (SFP_CHIP_ORIGINAL, never replaced); (2) the journal —
 * the image before and the target — is written to a temporary name, synced, renamed into place and its directory synced;
 * only then (3) the one write(2) to the driver; (4) the journal is deleted (and the directory synced) after a write that
 * returned 256, and after any failure that left the chip holding one of the two images (before or target). The journal
 * matters only while the chip holds NEITHER image (a power cut between pages, a failure part-way): then it is kept.
 *
 * THE JOURNAL AT A START. Every start of the monitor and every `sfp_i2c -d yes` looks for it first: damaged (length, magic or
 * CRC) = moved aside to SFP_CHIP_JOURNAL_BAD and never used; whole and the chip equals its target or its image before =
 * nothing to finish, the journal is deleted (the ordinary path decides what is written next); whole and the chip equals
 * neither image = the target is written again while chip_write is 1, else it is reported and left as it is. The monitor then
 * makes one ordinary attempt at its start (chip_write 1 only), as at a SIGHUP.
 *
 * Log lines name the fields (by their option names), never a value: the vendor serial is personal. */ /*@ TASKS #893 b; the
 * #893 wave's CONTRACT.md §5-§6 and DESIGN.md PART B; the driver's half is mod_sfp_i2c's write routine (hp_chip_write) */
#include "sfp_i2c.h"
#include "sfp_chip.h"
#include "sfp_io.h"
#include "sfp_rd.h"
#include "gpon_keys.h"
#include "ucf/ucf.h"
#include "io/io.h"
#include "slog/slog.h"
#include "mono/mono.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/stat.h>

#define CW_KEY "sfp_eeprom.default.chip_write"
#define STATS_CAP 4096u

/* sfp_eeprom.default.chip_write: '1' allows the write — gk_flag, the option table's one flag rule */
bool sfp_chip_armed(void)
{
	char v[8];
	return gk_flag("sfp_eeprom.default.chip_write", ucf_get_str(CW_KEY, v, sizeof v) >= 0 ? v : NULL);
}

static void stats_read(char *txt)
{
	long n = sio_read_vpe1_stats(txt, STATS_CAP - 1);
	txt[n > 0 ? n : 0] = 0;
}

/* one line to the log (and to stderr for `-d yes`, as its other lines) */
static void ATTR_PRINTF(3, 4) say(int prio, bool to_stderr, const char *fmt, ...)
{
	char t[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(t, sizeof t, fmt, ap);
	va_end(ap);
	slog(prio, "%s", t);
	if (to_stderr) ERR("sfp_i2c: %s\n", t);
}

/* the engine's A0h bank as the driver's view says now: off (0xff) = another device, the board's own chip, answers the router */
static bool bank_off(const char *txt)
{
	struct sfp_census c;
	return sfp_census_parse(txt, &c) == 0 && c.have_bank && c.bank[0] == 0xFFu;
}
bool sfp_chip_answers(void)
{
	static char txt[STATS_CAP];
	stats_read(txt);
	return bank_off(txt);
}

/* why the module cannot write this board's chip, NULL when it can: kernel (the driver has no write) · no_chip (the census found
 * nothing at 0x50, or no valid module data there) · second_device (0x51 not free at the census) · engine (the module answers
 * A0h itself). The driver checks all of this again; this is what the status and the log say beforehand. */
static const char *why_not(const char *txt)
{
	struct sfp_census c;
	if (sio_chip_a0_writable() != 1) return "kernel";
	if (sfp_census_parse(txt, &c) || !c.ran || c.v[0] != SFP_CENSUS_OCCUPIED || !sfp_chip_valid()) return "no_chip";
	if (c.v[1] != SFP_CENSUS_FREE) return "second_device";
	if (!bank_off(txt)) return "engine";
	return NULL;
}

static int journal_state(void)
{
	struct stat st;
	if (!stat(SFP_CHIP_JOURNAL, &st)) return SFP_CJ_PENDING;
	if (!stat(SFP_CHIP_JOURNAL_BAD, &st)) return SFP_CJ_BAD;
	return SFP_CJ_NONE;
}

/* the last attempt that stopped before the driver (journal / pending / unreadable): the status shows it as `refused` with that
 * word until the driver is asked again, whose own line then speaks */
static struct { char w[16]; u32 at_s; } g_stop;
static void stop_set(const char *w)
{
	strlcpy(g_stop.w, w, sizeof g_stop.w);
	g_stop.at_s = (u32)(mono_ms() / 1000u);
}

void sfp_chip_view_get(struct sfp_chip_view *v)
{
	static char txt[STATS_CAP];
	stats_read(txt);
	memset(v, 0, sizeof *v);
	v->why_not = why_not(txt);
	v->supported = !v->why_not;
	v->armed = sfp_chip_armed();
	v->journal = journal_state();
	sfp_chip_stats_parse(txt, &v->st);
	strlcpy(v->stop, g_stop.w, sizeof v->stop);
	v->stop_at_s = g_stop.at_s;
}

/* ------------------------------------------------------------------------------------ the files */
static int dir_sync(void)
{
	int fd = open(SFP_CHIP_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0) return -errno;
	int r = fsync(fd) ? -errno : 0;
	close(fd);
	return r;
}

/* the chip's first content, once: an existing record is never replaced */
static int original_keep(const u8 *chip)
{
	struct stat st;
	if (!stat(SFP_CHIP_ORIGINAL, &st)) return 0;
	mkdir(SFP_CHIP_DIR, 0755);
	int r = io_replace_file(SFP_CHIP_ORIGINAL, chip, 256, 0600);
	if (!r) r = dir_sync();
	if (r) slog(LOG_ERR, "the chip's first content could not be kept in %s (error %d)", SFP_CHIP_ORIGINAL, r);
	else slog(LOG_NOTICE, "the chip's first content is kept in %s", SFP_CHIP_ORIGINAL);
	return r;
}

/* written, synced and in place — or not at all (then nothing goes to the driver) */
static int journal_put(const u8 *before, const u8 *target)
{
	static u8 j[SFP_CHIP_JRN_LEN];
	mkdir(SFP_CHIP_DIR, 0755);
	sfp_chip_jrn_build(j, before, target);
	int r = io_replace_file(SFP_CHIP_JOURNAL, j, sizeof j, 0600);   /* temporary name, fsync, rename */
	if (!r) r = dir_sync();                                         /* the rename itself made lasting, checked */
	explicit_bzero(j, sizeof j);
	if (r) slog(LOG_ERR, "the journal %s could not be written (error %d)", SFP_CHIP_JOURNAL, r);
	return r;
}

static void journal_drop(void)
{
	int r = unlink(SFP_CHIP_JOURNAL) && errno != ENOENT ? -errno : dir_sync();
	if (r) slog(LOG_ERR, "the journal %s could not be removed (error %d): the next start finds the chip written and removes it",
		    SFP_CHIP_JOURNAL, r);
}

/* ------------------------------------------------------------------------------------ one write */
struct cw_res { bool ok, kept; char word[20]; };

/* the one write(2) of `target` and what follows it. before / jtarget = the journal's two images (jtarget is `target` except for
 * the test write, whose journal holds the chip as it was); drop_ok = remove the journal after a write that returned 256. The reason word is the
 * driver's own, from its stats line when that line is this write's (its time moved) — EIO alone covers five words — else the
 * errno's. After ANY failure the journal matters only while the chip holds NEITHER image: a copy equal to the journal's image
 * before or to its target removes it (nothing to finish); a copy equal to neither, or one that cannot be read, keeps
 * it for the next start. */
static void cw_write(const u8 *before, const u8 *jtarget, const u8 *target, bool drop_ok, struct cw_res *res)
{
	static char txt[STATS_CAP];
	static u8 copy[257];
	struct sfp_chip_stats s0, s1;
	g_stop.w[0] = 0;                                        /* the driver judges this one: its line speaks from now on */
	stats_read(txt);
	sfp_chip_stats_parse(txt, &s0);
	long r = sio_write_chip_a0(target, 256);
	stats_read(txt);
	sfp_chip_stats_parse(txt, &s1);
	bool fresh = s1.have_write && s1.state != SFP_CW_NEVER && (!s0.have_write || s1.at_us != s0.at_us);
	memset(res, 0, sizeof *res);
	res->ok = r == 256;
	if (res->ok) {
		if (drop_ok) journal_drop();
		res->kept = !drop_ok;
		return;
	}
	strlcpy(res->word, fresh && s1.state >= SFP_CW_REFUSED && s1.reason[0] ? s1.reason : sfp_chip_errno_word(r < 0 ? (int)-r : 0),
		sizeof res->word);
	res->kept = true;
	if (sio_read_chip_a0(copy, sizeof copy) == 256 && (!memcmp(copy, before, 256) || !memcmp(copy, jtarget, 256))) {
		journal_drop();                                 /* the chip holds one of the two images: nothing to finish */
		res->kept = false;
	}
	explicit_bzero(copy, sizeof copy);
}

/* the sentence of a reason word; a word this program does not know (a newer driver's) is named as the driver said it */
static const char *said(const char *w)
{
	static char t[160];
	if (sfp_chip_word_known(w)) return sfp_chip_say(w);
	snprintf(t, sizeof t, "%s (the driver's word: %.20s)", sfp_chip_say(NULL), w ? w : "");
	return t;
}

/* what happens next to a write whose journal stays — never a promise the code does not keep: a refusal `target` with the journal
 * kept is the tear the module cannot repair (the chip holds a byte outside the fields and its checksums are right, so the strict
 * rule judges it): every later start meets the same refusal */
static const char *kept_clause(const struct cw_res *r)
{
	if (!r->kept) return "";
	if (!strcmp(r->word, "target"))
		return "; the module cannot complete it: the chip holds a value outside the six fields that it may not change";
	if (strstr(said(r->word), "next start")) return "";               /* the sentence already says when it is tried again */
	return "; the write is completed at the next start while sfp_eeprom.default.chip_write is 1";
}

/* ------------------------------------------------------------------------------------ the journal at a start */
/* SFP_CJ_NONE when no journal is left, SFP_CJ_PENDING when it stays, SFP_CJ_BAD when a damaged one was moved aside */
static int roll(bool to_stderr)
{
	static u8 buf[SFP_CHIP_JRN_LEN + 1], before[256], target[256], copy[257];
	int st = SFP_CJ_PENDING;
	long n = io_read_file(SFP_CHIP_JOURNAL, (char *)buf, sizeof buf);
	if (n == -ENOENT) return SFP_CJ_NONE;
	if (n < 0 && n != -EFBIG) {
		say(LOG_ERR, to_stderr, "the journal of an unfinished write of the module's EEPROM chip could not be read (error %ld): "
		    "left as it is", n);
		return SFP_CJ_PENDING;
	}
	if (!sfp_chip_jrn_parse(buf, n, before, target)) {
		int r = rename(SFP_CHIP_JOURNAL, SFP_CHIP_JOURNAL_BAD) ? -errno : dir_sync();
		if (r) say(LOG_ERR, to_stderr, "the journal of an unfinished write of the module's EEPROM chip is damaged and could not be "
			   "moved aside (error %d); it is never used", r);
		else say(LOG_ERR, to_stderr, "the journal of an unfinished write of the module's EEPROM chip is damaged: moved aside to "
			 "%s, never used", SFP_CHIP_JOURNAL_BAD);
		st = r ? SFP_CJ_PENDING : SFP_CJ_BAD;
		goto out;
	}
	if (sio_read_chip_a0(copy, sizeof copy) != 256) {
		say(LOG_ERR, to_stderr, "an unfinished write of the module's EEPROM chip is left as it is: %s", sfp_chip_say("unreadable"));
		goto out;
	}
	/* the journal matters only while the chip holds NEITHER image: equal to one of them there is nothing to finish, and the
	 * ordinary path decides what is written next, from the options as they are now */
	if (!memcmp(copy, target, 256) || !memcmp(copy, before, 256)) {
		journal_drop();
		say(LOG_NOTICE, to_stderr, "an unfinished write of the module's EEPROM chip %s: its journal is removed",
		    !memcmp(copy, target, 256) ? "had finished" : "had not changed the chip");
		st = SFP_CJ_NONE;
		goto out;
	}
	const char *w = !sfp_chip_armed() ? "not_armed" : sio_chip_a0_writable() != 1 ? "kernel" : original_keep(before) ? "journal" : NULL;
	if (w) {
		say(LOG_WARNING, to_stderr, "an unfinished write of the module's EEPROM chip is left as it is: %s", sfp_chip_say(w));
		goto out;
	}
	struct cw_res r;
	cw_write(before, target, target, true, &r);
	if (r.ok) say(LOG_NOTICE, to_stderr, "an unfinished write of the module's EEPROM chip was completed");
	else say(LOG_ERR, to_stderr, "an unfinished write of the module's EEPROM chip could NOT be completed: %s%s", said(r.word),
		 kept_clause(&r));
	st = r.kept ? SFP_CJ_PENDING : SFP_CJ_NONE;
out:
	explicit_bzero(buf, sizeof buf);
	explicit_bzero(before, sizeof before);
	explicit_bzero(target, sizeof target);
	explicit_bzero(copy, sizeof copy);
	return st;
}

int sfp_chip_start(bool to_stderr)
{
	return roll(to_stderr);
}

/* ------------------------------------------------------------------------------------ the monitor's write (a0v_live) */
void sfp_chip_a0v(u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], u32 set, bool at_start)
{
	static char txt[STATS_CAP];
	static u8 copy[257], target[256];
	char names[128];
	if (at_start && !sfp_chip_armed()) return;          /* at the start only an armed write is an attempt (a0v_boot said the rest) */
	if (at_start && journal_state() == SFP_CJ_PENDING) return;   /* the start's journal rule just ran and left it: said there */
	sfp_a0v_names(names, sizeof names, set);
	/* a write that did not finish first (a power cut leaves a chip that may not even read as valid module data any more) */
	if (journal_state() == SFP_CJ_PENDING && sfp_chip_armed() && roll(false) == SFP_CJ_PENDING) {
		slog(LOG_ERR, "A0 vendor fields not written into the module's own EEPROM chip (%s): %s", names, sfp_chip_say("pending"));
		stop_set("pending");
		return;
	}
	stats_read(txt);
	const char *w = why_not(txt);
	if (w) {
		slog(LOG_WARNING, "A0 vendor fields not written into the module's own EEPROM chip (%s): %s", names, sfp_chip_say(w));
		return;
	}
	if (sio_read_chip_a0(copy, sizeof copy) != 256) {
		slog(LOG_ERR, "A0 vendor fields not written into the module's own EEPROM chip (%s): %s", names, sfp_chip_say("unreadable"));
		stop_set("unreadable");
		return;
	}
	u32 ch = sfp_chip_target(copy, want, set, target);
	if (!ch) goto out;                                  /* the chip already holds every configured field */
	sfp_a0v_names(names, sizeof names, ch);
	if (!sfp_chip_armed()) {
		slog(LOG_NOTICE, "A0 vendor fields not written into the module's own EEPROM chip (%s): %s", names, sfp_chip_say("not_armed"));
		goto out;
	}
	if (original_keep(copy) || journal_put(copy, target)) {
		slog(LOG_ERR, "A0 vendor fields not written into the module's own EEPROM chip (%s): %s", names, sfp_chip_say("journal"));
		stop_set("journal");
		goto out;
	}
	struct cw_res r;
	cw_write(copy, target, target, true, &r);
	if (r.ok) slog(LOG_NOTICE, "A0 vendor fields written into the module's own EEPROM chip: %s (the router reads them at its next "
		       "read of the module)", names);
	else slog(LOG_ERR, "A0 vendor fields NOT written into the module's own EEPROM chip (%s): %s%s", names, said(r.word),
		  kept_clause(&r));
out:
	explicit_bzero(copy, sizeof copy);
	explicit_bzero(target, sizeof target);
}

/* ------------------------------------------------------------------------------------ sfp_i2c --chip-test */
static void print_stats(void)
{
	static char txt[STATS_CAP];
	char l[256];
	stats_read(txt);
	sfp_chip_stats_lines(txt, l, sizeof l);
	if (!l[0]) { OUT("    (the driver's stats view has no chip lines)\n"); return; }
	for (char *p = l, *e; *p; p = *e ? e + 1 : e) {
		for (e = p; *e && *e != '\n'; e++) {}
		OUT("    %.*s\n", (int)(e - p), p);
	}
}

static void step(int k, const char *what, bool ran, bool ok, const char *word)
{
	if (!ran) OUT("chip test: step %d of 4: %s: not run (step 1 wrote nothing)\n", k, what);
	else if (ok) OUT("chip test: step %d of 4: %s: ok\n", k, what);
	else OUT("chip test: step %d of 4: %s: FAILED: %s\n", k, what, word ? said(word) : "the chip holds other values");
	print_stats();
}

/* byte 255 (outside every field and checksum: the driver admits exactly this one-byte change for a test) inverted, read back,
 * put back, read back. The journal holds the chip as it was as its TARGET, so a power cut anywhere in the test is undone at the
 * next start. 0 = all four steps passed, 1 = not run or a step failed. */
int sfp_chip_test(void)
{
	static char txt[STATS_CAP];
	static u8 copy[257], inv[256], back[257];
	char what[64];
	struct cw_res r1, r3;
	if (!sfp_chip_armed()) { OUT("chip test: not run: %s\n", sfp_chip_say("not_armed")); return 1; }
	if (roll(true) == SFP_CJ_PENDING) { OUT("chip test: not run: %s\n", sfp_chip_say("pending")); return 1; }
	stats_read(txt);
	const char *w = why_not(txt);
	if (w) { OUT("chip test: not run: %s\n", sfp_chip_say(w)); return 1; }
	if (sio_read_chip_a0(copy, sizeof copy) != 256) { OUT("chip test: not run: %s\n", sfp_chip_say("unreadable")); return 1; }
	if (original_keep(copy) || journal_put(copy, copy)) { OUT("chip test: not run: %s\n", sfp_chip_say("journal")); return 1; }
	memcpy(inv, copy, 256);
	inv[255] = (u8)~copy[255];
	snprintf(what, sizeof what, "write byte 255 inverted (0x%02x -> 0x%02x)", copy[255], inv[255]);
	cw_write(copy, copy, inv, false, &r1);
	step(1, what, true, r1.ok, r1.word);
	bool wrote = r1.ok || r1.kept;                      /* step 1 left the chip as it was (journal dropped): nothing to check or undo */
	bool ok2 = wrote && sio_read_chip_a0(back, sizeof back) == 256 && !memcmp(back, inv, 256);
	step(2, "read back: byte 255 holds the inverted value", wrote, ok2, NULL);
	if (wrote) cw_write(copy, copy, copy, true, &r3);
	step(3, "write byte 255 back", wrote, wrote && r3.ok, wrote ? r3.word : NULL);
	bool ok4 = wrote && sio_read_chip_a0(back, sizeof back) == 256 && !memcmp(back, copy, 256);
	step(4, "read back: the chip holds its content as before the test", wrote, ok4, NULL);
	bool pass = r1.ok && ok2 && r3.ok && ok4;
	if (pass) OUT("chip test: passed: the module wrote the chip, read it back and put it back as it was\n");
	else OUT("chip test: FAILED%s\n", journal_state() == SFP_CJ_PENDING ? "; the chip is put back as it was at the next start" : "");
	slog(pass ? LOG_NOTICE : LOG_ERR, "chip test (sfp_i2c --chip-test): %s", pass ? "passed" : "FAILED");
	explicit_bzero(copy, sizeof copy);
	explicit_bzero(back, sizeof back);
	return pass ? 0 : 1;
}
