/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_flashbad.h — the U-Boot variable `flash_bad`: the flash slots a flash test RETIRED (W840, TASKS #638 step 5). Written only by
 * `omng flash_test` (src/flash_test/ft.h), together with image<N>_is_valid=0, when a block of the slot failed: "image1:5,17" —
 * entries separated by blanks, each "image<N>" optionally followed by ":<failing blocks>" (informational). A retired slot is never
 * written again by our tools: flash_test refuses it, `config_onu switch` refuses to start it, the U-Boot page reports it as not
 * bootable (so marking it valid is refused), install.sh's free-slot write refuses it. Class "factory hardware" (W834 §3.1): kept by a reset,
 * restored only on the same module (W841's unit snapshot classes it UE_C_FACTORY). Clearing it is a deliberate hand edit.
 * PURE (no syscall): host tests include it as is. */
#ifndef OMNG_FLASHBAD_H
#define OMNG_FLASHBAD_H

#include <stdbool.h>

#define OMNG_FLASH_BAD_VAR "flash_bad"

/* the entry [p, e) names slot s: "image<s>" alone or followed by ':' */
static inline bool omng_flash_bad_entry(const char *p, const char *e, int s)
{
	return e - p >= 6 && p[0] == 'i' && p[1] == 'm' && p[2] == 'a' && p[3] == 'g' && p[4] == 'e' && p[5] == (char)('0' + s) &&
	       (e - p == 6 || p[6] == ':');
}

/* does the value v retire slot s (0 / 1)? NULL / "" = no */
static inline bool omng_flash_bad_names(const char *v, int s)
{
	if (!v || (s != 0 && s != 1)) return false;
	for (const char *p = v; *p;) {
		while (*p == ' ' || *p == '\t') p++;
		const char *e = p;
		while (*e && *e != ' ' && *e != '\t') e++;
		if (e > p && omng_flash_bad_entry(p, e, s)) return true;
		p = e;
	}
	return false;
}

#endif
