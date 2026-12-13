/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_ubus.h — a call of a ubus object from a STATIC omng applet: staging_dir has no libubus.a, so the applet runs the
 * image's ubus command line (/bin/ubus -t S call OBJ METHOD JSON) and reads its reply back (the monitor, omci_pipe,
 * omci_simulate, the agent). MIPS. */
#ifndef OMNG_UBUS_H
#define OMNG_UBUS_H

#include "base/base.h"
#include "str/str.h"

#define OMNG_UBUS_BIN "/bin/ubus"

/*@ `ubus -t <secs> call <obj> <method> <json>`: the reply (the CLI's JSON text) in out; ubus's exit code, < 0 = not started.
 * The CLI's codes (ubus cli.c, read 2026-10-25 in ubus-2026.09.25): 0 answered; 4 no such object (the lookup's status); a failed
 * call's status S as -S, i.e. 256 - S, whenever its stderr is no terminal (always here): 249 a timeout (7), 253 no such method
 * (3), 254 an argument refused (2); 255 no ubusd. The wait is ubus's own -t plus 15 s. */
int omng_ubus_call(const char *obj, const char *method, const char *json, u32 secs, char *out, u32 cap, bool quiet);
/*@ the same, saying how much of the reply was kept (*len), whether more came than cap - 1 bytes (*truncated: a reply cut there is
 * not JSON any more — W914, omci_pipe's pages of omcid's `cli`) and, when the CLI did not start, why (*spawn_err: the errno, 0
 * otherwise); each may be NULL */
int omng_ubus_call_ex(const char *obj, const char *method, const char *json, u32 secs, char *out, u32 cap, bool quiet, u32 *len,
		      bool *truncated, int *spawn_err);

/* the string member `key` of that JSON reply (top level or not: the first `"key": "`), unescaped into out (at most cap-1
 * bytes + NUL): its length, or -1 when there is none or an escape is no character. \uXXXX is its character's UTF-8 bytes
 * (lib/json jv_esc_utf8, the one reading). */
long omng_json_member_str(const char *doc, const char *key, char *out, u32 cap);
/* the unsigned number member `key`: true and *v, or false */
bool omng_json_member_u32(const char *doc, const char *key, u32 *v);

/* a JSON string of the n bytes at s, BYTE-EXACT through the ubus CLI's parser (json-c): '"' and '\\' escaped, bytes below
 * 0x20 as \n \t \r or \u00XX, every other byte (UTF-8 or not) as it is. omng_json_strn turns a byte that is not UTF-8 into
 * the code point of the same number, which json-c then writes back as two bytes. A NUL cannot be carried (ubus strings end
 * there): the caller refuses such a text. */
void omng_json_raw(strbuf *sb, const char *s, u32 n);

#endif
