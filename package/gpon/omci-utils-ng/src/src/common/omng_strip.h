/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_strip.h — the omci-ng/1 personal-data stripper (D12) as a library: libomng_strip.a (W891, TASKS #657).
 *
 * The SAME rule and verdicts as the program `omng_strip [--keep-personal] <schema> <tool> <doc>` (omng_strip.c, whose header
 * is the contract): the program and this library are one source file. The logger (gpon-pon-watch) links it to strip each
 * /var/run/omci-ng document in process instead of running the program once per changed document (W886 R5): the schema is
 * read and compiled ONCE (omng_strip_schema_load), then every document is stripped with it (omng_strip_path / _doc).
 * Installed by the omci-utils-ng OpenWrt package to the staging dir (Build/InstallDev): $(STAGING_DIR)/usr/include/omng_strip.h
 * and $(STAGING_DIR)/usr/lib/libomng_strip.a — one object whose only global symbols are the functions below.
 *
 * Memory: the compiled schema is one read-only anonymous mapping (omng_strip_schema_bytes: its size); each document gets its own
 * mapping for the length of the call. The text a call returns is malloc()ed — the caller free()s it.
 * Not thread-safe per schema object only in the trivial sense: a compiled schema is never written after the load (it is mapped
 * read-only), so concurrent calls on one schema are safe.
 */
#ifndef OMNG_STRIP_H
#define OMNG_STRIP_H

#include <stddef.h>
#include <sys/stat.h>

struct omng_strip_schema;

/* Read the schema file at path (the rule the program reads it by: a regular file of at most 1 MiB) and compile it for one
   mode (keep_personal: the program's --keep-personal). NULL with *err (a static text) when the program would refuse every
   document for this schema. *st (when st is not NULL): the file's identity as read — a caller recompiles when it changes. */
struct omng_strip_schema *omng_strip_schema_load(const char *path, int keep_personal, struct stat *st, const char **err);
void omng_strip_schema_free(struct omng_strip_schema *s);
/* the bytes the compiled schema keeps mapped */
size_t omng_strip_schema_bytes(const struct omng_strip_schema *s);

/* Strip the document at path (read as the program reads it) for tool: 0 and *out = the stripped document, one line of JSON +
   "\n" (*out_len bytes, NUL-terminated, malloc()ed) — byte for byte the program's stdout; or -1 with *err (a static text that
   never quotes the document) where the program exits 2. */
int omng_strip_path(const struct omng_strip_schema *s, const char *tool, const char *path, char **out, size_t *out_len,
                    const char **err);
/* the same for a document already in memory (dlen bytes) */
int omng_strip_doc(const struct omng_strip_schema *s, const char *tool, const char *doc, size_t dlen, char **out, size_t *out_len,
                   const char **err);

#endif
