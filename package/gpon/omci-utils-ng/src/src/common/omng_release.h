/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_release.h — THE reader of the image's release files: /etc/peterpon_release (ours: src/common/release_write.sh writes it at
 * the package's install, every value double-quoted), /etc/openwrt_release (base-files, single-quoted) and /usr/lib/os-release
 * (base-files, double-quoted). All three are os-release(5) files, so one reader with one syntax serves them.
 *
 * THE SYNTAX, strict os-release(5): one assignment per line, KEY=VALUE, KEY [A-Za-z_][A-Za-z0-9_]*, no blank around the '='; a
 * blank line or a line starting with '#' is skipped. VALUE is one of
 *   - empty;
 *   - an unquoted run of the characters a POSIX shell word needs no quoting for: A-Z a-z 0-9 and _ @ % + = : , . / -;
 *   - one single-quoted string ('…': no escape, no ' inside);
 *   - one double-quoted string ("…"): a backslash escapes ", \, $ or ` (the backslash is dropped); before any other character
 *     it stays, as in the shell; an unescaped $ or ` is refused (the shell would expand it).
 * Nothing may follow the closing quote. A line of the requested KEY that breaks these rules makes the key ABSENT ("" and false),
 * never a guess; when the KEY is assigned twice the last assignment counts (the shell's rule).
 * omng_release_get is built for the MIPS programs only (lib/io); omng_release_parse for the host tests too.
 * Bounded: the file is read whole into OMNG_RELEASE_MAX bytes; a larger file is unreadable (false). The path is a parameter, so a
 * tool reading under a root (the agent, gh_issue) passes its own.
 * ⚠ Only the RUNNING image's files: the image that carries this reader also wrote its peterpon_release in this syntax. A reader of
 * OLD data (another slot's files, an earlier report) must accept the unquoted form release files had before (W1337) — not this.
 */
#ifndef OMNG_RELEASE_H
#define OMNG_RELEASE_H

#include <stdbool.h>
#include <stddef.h>

#define OMNG_RELEASE_MAX 4096u

/* KEY's value from the release file at path into out (cap bytes, NUL-terminated). true = the key is assigned with a well-formed
 * value that fits (an empty value is true with ""); false = the file cannot be read or is larger than OMNG_RELEASE_MAX, the key is
 * not assigned, its line is malformed, or the value does not fit — out is "" then. */
bool omng_release_get(const char *path, const char *key, char *out, size_t cap);

/* the same over a text already in memory (len bytes, need not be NUL-terminated): the parser alone, for the tests */
bool omng_release_parse(const char *text, size_t len, const char *key, char *out, size_t cap);

#endif
