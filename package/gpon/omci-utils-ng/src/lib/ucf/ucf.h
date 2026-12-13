/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ucf.h — UCI (/etc/config/<pkg>) reader and transactional writer, compatible with libuci's file format.
 *
 * MODEL OF RECORD: libuci 2025.12.02 (openwrt-build/.../uci-2025.12.02~66127cd7/{file,list,util,delta}.c), read
 * 2026-09-25. What is reproduced, and where it comes from (DATA, file:function):
 *   · statements `package` `config` `option` `list` (and their one-letter forms p/c/o/l), `;` separators, `#`
 *     comments, '...' (no escapes, may span lines), "..." (backslash takes the next byte literally, may span
 *     lines), unquoted words with backslash escapes, backslash-newline continuation, adjacent quoted/unquoted
 *     pieces concatenating ('a'"b"c == abc)                                                 file.c:parse_str & co
 *   · STRICT mode as the uci CLI runs it (UCI_FLAG_STRICT is libuci's default): extra arguments, an invalid name,
 *     a redeclared section of a different type are PARSE ERRORS and the load fails         file.c, libuci.c:59
 *   · `option x ''` deletes x (uci_set with an empty value); a redeclared `config t 'name'` MERGES into the first
 *     one (position kept, type updated); `list` after `option` converts the string to a list whose first item is
 *     the old string                                                                      list.c:uci_set/add_list
 *   · anonymous section auto-names "cfg%02x%04x" = (sections added so far, djb-hash(type) & 0xffff) as uci
 *     2025 computes them at add time — used only to resolve delta lines that name them      list.c:uci_fixup_section
 *   · export byte-for-byte like uci_export_package(header=false): "\nconfig T 'N'\n\toption K 'V'\n\tlist K 'V'\n"
 *     ... "\n", anonymous sections without a name, ' escaped as '\''                        file.c:uci_export_package
 *   · deltas in the save dir (/tmp/.uci/<pkg>): CHANGE, '+' ADD, '-' REMOVE (incl. list index), '|' LIST_ADD,
 *     '~' LIST_DEL, '@' RENAME, '^' REORDER; a malformed line is skipped like libuci does    delta.c
 *   · commit: flock(LOCK_EX) on the config file, `.<pkg>.uci-XXXXXX` temp in the same dir, fsync, chmod to the
 *     old mode, rename; the delta file is merged and truncated under its own flock           file.c:uci_file_commit
 * LIMITS (documented, not silently wrong):
 *   · sizes: the model lives in a caller arena; a file larger than the read buffer returns -EFBIG.
 *   · uci's older (stock2-era) anonymous-name hash included option values; a delta line from THAT libuci naming
 *     an anonymous section by cfgXXXXXX may not resolve here (-ENOENT, line skipped). @type[N] always works.
 *   · conf2dir / `uci -P` overlays and the rpcd per-session save dirs are not read.
 *   · no `uci show`-style extended output; getters return raw values.
 * WRITING IS TRANSACTIONAL ONLY: ucf_commit_ops() takes flock(LOCK_EX) on the config file, CHECKS THAT THE
 * LOCKED FD IS STILL THE FILE AT THE PATH (fstat vs stat: st_dev/st_ino — a committer that held the lock while we
 * waited has renamed a new file over it; then it re-opens and locks again, at most 5 times within one 5 s budget,
 * else -EAGAIN), re-reads the file under the lock, applies pending deltas, then the caller's ops, and replaces
 * the file atomically while STILL holding the lock. Consequences (W487 U1, regression test tests/uci_race.sh):
 *   · between ucf_commit_ops callers (config_onu, monitor, …) no committed change is lost;
 *   · against libuci (the uci CLI, rpcd/LuCI) a window remains that we cannot close from this side: libuci's
 *     uci_file_commit releases its lock BEFORE its rename (uci file.c:819 close, :822 rename), so a commit of ours
 *     that gets the lock in that gap sees the old file as current; and a libuci commit waiting on OUR lock parses
 *     the inode it locked. Two libuci writers have the same hole.
 * The in-memory mutators exist for the codec and the tests.
 */
#ifndef LIB_UCF_H
#define LIB_UCF_H

#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"

typedef struct ucf_val { struct ucf_val *next; char *v; } ucf_val;
typedef struct ucf_opt {
	struct ucf_opt *next;
	char *name;
	bool is_list;
	ucf_val *vals;      /* string: exactly one; list: 0..n in order */
} ucf_opt;
typedef struct ucf_sec {
	struct ucf_sec *next;
	char *type;
	char *name;            /* explicit name, or the generated cfgXXXXXX for an anonymous section */
	bool anonymous;
	ucf_opt *opts;
} ucf_sec;
typedef struct ucf_pkg {
	char name[64];
	ucf_sec *secs;
	u32 n_section;
	struct arena *a;
	int err_line;          /* 1-based line of the first parse error, 0 if none */
	const char *err;       /* static reason string */
} ucf_pkg;

/* ---- codec (PURE) ---- */
bool ucf_valid_name(const char *s);        /* option / section name: [A-Za-z0-9_]+ */
bool ucf_valid_type(const char *s);        /* section type: bytes 33..126 */
bool ucf_valid_package(const char *s);     /* [A-Za-z0-9_-]+ (stricter than libuci: it is a path component) */
int ucf_init(ucf_pkg *p, struct arena *a, const char *pkgname);
/* Parse `len` bytes (need not be NUL-terminated). -EBADMSG on a parse error (p->err, p->err_line). */
int ucf_parse(ucf_pkg *p, const char *text, u32 len);
int ucf_export(const ucf_pkg *p, strbuf *out);
/* Apply a pending delta (/tmp/.uci/<pkg>): a line malformed by its own text is skipped, as libuci does (*skipped counts it).
 * 0, or -ENOMEM when the arena ran out (the model then holds only part of the delta: grow the arena and start again). */
int ucf_apply_delta(ucf_pkg *p, const char *text, u32 len, u32 *applied, u32 *skipped);
/* sec: "name", "cfgXXXXXX", "@type[N]", "@[N]" (N may be negative: from the end) */
ucf_sec *ucf_find_sec(const ucf_pkg *p, const char *sec);
ucf_opt *ucf_find_opt(const ucf_sec *s, const char *opt);
/* Exactly what `uci get pkg.sec[.opt]` prints (without the newline): the string, the list items joined by ' ',
 * or (opt == NULL) the section type. -ENOENT if absent, -ENOBUFS on overflow. */
int ucf_get_joined(const ucf_pkg *p, const char *sec, const char *opt, strbuf *out);
/* Mutators with uci_set/uci_add_list/uci_delete semantics. opt == NULL: section level (set = create/retype). */
int ucf_set(ucf_pkg *p, const char *sec, const char *opt, const char *value);
int ucf_delete(ucf_pkg *p, const char *sec, const char *opt);
int ucf_add_list(ucf_pkg *p, const char *sec, const char *opt, const char *value);
int ucf_del_list(ucf_pkg *p, const char *sec, const char *opt, const char *value);
/* uci rename of a section: it becomes `name` where it stands (options, order, @type[N] indices kept). 1 renamed, 0 already so,
 * -EINVAL an invalid name, -ENOENT no such section, -EEXIST another section has that name (libuci would make a duplicate). */
int ucf_rename(ucf_pkg *p, const char *sec, const char *name);
/* Split "pkg.sec[.opt][=value]" in place (uci_parse_ptr rules). Any out pointer may be NULL. */
int ucf_split_ptr(char *s, char **pkg, char **sec, char **opt, char **val);

/* ---- file layer (SYS) ---- */
#if defined(__mips__)
struct ucf_dirs { const char *confdir, *savedir; };  /* NULL fields = "/etc/config", "/tmp/.uci" */
enum ucf_opk { UCF_SET, UCF_DELETE, UCF_ADD_LIST, UCF_DEL_LIST };
struct ucf_op { enum ucf_opk op; const char *sec, *opt, *val; };
/* Load a package (flock LOCK_SH while reading, then the pending delta applied) into p. `buf` holds the raw
 * file; the model is built in `a`. */
int ucf_load(ucf_pkg *p, struct arena *a, const char *pkg, const struct ucf_dirs *d,
		       char *buf, u32 bufcap);
/* Transaction: lock, re-read, apply pending delta (then truncate it), apply ops in order, write atomically.
 * If the ops change nothing and there was no delta, the file is NOT rewritten (returns 0, *changed = false).
 * An arena too small for the delta: -ENOMEM before anything is written, the delta left as it was (the caller grows and retries). */
int ucf_commit_ops(const char *pkg, const struct ucf_op *ops, u32 nops, const struct ucf_dirs *d,
			     struct arena *scratch, bool *changed);
/*@ The same transaction with the change made by `edit` ON THE MODEL READ UNDER THE LOCK (N3, 2026-11-25: a change that must be
 * decided from the file as it is when written — the MAC home plan — never from an earlier read another writer may have
 * changed). edit returns < 0 to abort (nothing written; returned), 0 nothing changed, > 0 changed. It may run more than once
 * when a caller retries with a larger arena: it must decide from the model alone. */
typedef int (*ucf_edit_fn)(ucf_pkg *p, void *ctx);
int ucf_commit_edit(const char *pkg, ucf_edit_fn edit, void *ctx, const struct ucf_dirs *d, struct arena *scratch,
		    bool *changed);
/*@ GROWING BUFFERS (TASKS #493 W722 in config_onu, #574 W727 in the monitor). ucf needs about FOUR times a package's
 * largest value in its arena for a commit (the file copy, parse_str's kept token, val_alloc's duplicate, the export) and
 * two to three for a load, so fixed buffers make a big package (a pasted multi-KB goi_config in /etc/config/gpon)
 * unreadable. The bounds below are THE size a tool accepts: config_onu (co_sys.c) and the monitor share them, so a gpon
 * file one of them accepts the other reads too.
 *   ucf_grow       replace *mem (cap *cap) by an anonymous mapping of at least `want` bytes, at least twice the old
 *                     size, at most `max` (page-rounded). `stat_mem` = a static buffer *mem may have started as (never
 *                     unmapped; NULL when there is none). false = already at max, or no memory (*mem unchanged). The
 *                     caller drops everything that pointed into the old buffer.
 *   ucf_load_grow  ucf_load() into b's mappings, grown and retried on -EFBIG (the file buffer: to the file's
 *                     size) or an arena exhausted (the parse latches a->failed and reports -EBADMSG): 0, or the
 *                     load's error once a bound is reached (-EFBIG past UCF_FILE_MAX). b starts zeroed; the
 *                     model in p lives in b's arena until ucf_big_free(b). */
#define UCF_FILE_MAX (4u << 20)
#define UCF_ARENA_MAX (32u << 20)
struct ucf_big { void *file, *arena; u32 file_cap, arena_cap; };
bool ucf_grow(void **mem, u32 *cap, void *stat_mem, u32 want, u32 max);
int ucf_load_grow(ucf_pkg *p, struct arena *a, const char *pkg, const struct ucf_dirs *d, struct ucf_big *b);
void ucf_big_free(struct ucf_big *b);
/* One-shot `uci get` (default dirs): the package read into the call's own buffers (ucf_load_grow), returned before it returns
 * — re-entrant. 0, the load's error (-ENOENT, -EFBIG past UCF_FILE_MAX, -ENOMEM, …) or ucf_get_joined's. */
int ucf_get_str(const char *path /* "pkg.sec.opt" */, char *out, u32 cap);
#endif

#endif
