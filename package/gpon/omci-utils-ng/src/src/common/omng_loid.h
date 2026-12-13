/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_loid.h — THE LOID pair a boot registers with: ONE implementation for its two readers (W876).
 *
 * WHY. Since DECISIONS D37 (W804, r658) omcid sends the OLT the CONFIGURED LOID / LOID password (gpon.onu.omci_loid / omci_lpwd)
 * and reads the U-Boot env (omci_loid / omci_lpwd, what config_onu + `sfp_i2c -g` leave there — stock2's only source) only when
 * the option says nothing usable; and with a PLOAM password configured too, `sfp_i2c -g` EMPTIES the env pair at every boot (the
 * A2 image holds one auth mode: the PLOAM password's, sfp_img.h). config_onu's credential-change check (co_cred_sys.c, TASKS #572)
 * read the env only, so on such a unit it said "LOID not set" at every boot and never saw a LOID change (the r660 spare
 * procedure, W852 §6 C). Both now take the pair through omng_loid_config below:
 *   omcid       src/omcid/omcid_config.c (the identity's cred_src / cred: ONU-G attributes 10 / 11, ME 65530)
 *   config_onu  src/config_onu/co_cred_sys.c cred_inputs (the record /etc/omci-ng/cred_change.state, its log line, its document)
 *
 * THE RULE, per credential i (0 the LOID, 1 the LOID password), on the option's text as the readers return it (present,
 *   possibly ""), TRIMMED already: a blank at either end is no part of a value (gpon_keys.h BLANKS) and the readers drop it —
 *   config_onu's co_uci_get (co_sys.c uci_get_v), omcid's uget (omcid_config.c); W1165 (TASKS #747) moved the trim there from
 *   here, where it was a second one on omcid's path — blank -> OMNG_LOID_ENV (config_onu writes
 *   nothing for it: update_sfp_i2c `if (nv[0])`, so the env holds what the boot uses); a byte >= 0x80 among its first
 *   OMNG_LOID_LEN(i) bytes -> OMNG_LOID_REFUSED, the env too (sfp_i2c set_field counts that write as a clear,
 *   sfp_loid_has_value, and -g mirrors nothing); else OMNG_LOID_CONFIG with `out` = those first OMNG_LOID_LEN(i) bytes (24 / 12:
 *   the A2 fields LOID 191..214, LOID password 215..226), cut at a newline (stock2's env read, sscanf "%64[^\n]"), NUL-terminated.
 * An ABSENT option is the env, like a blank one (the caller does not call this).
 *
 * PURE (no syscall): host tests include it as is. */
#ifndef OMNG_LOID_H
#define OMNG_LOID_H

enum { OMNG_LOID_ENV = 0, OMNG_LOID_CONFIG = 1, OMNG_LOID_REFUSED = 2 };   /* where credential i comes from */
#define OMNG_LOID_MAX 24                                                     /* the longer field: out holds MAX + 1 */
#define OMNG_LOID_LEN(i) ((i) ? 12u : 24u)
#define OMNG_LOID_KEY(i) ((i) ? "gpon.onu.omci_lpwd" : "gpon.onu.omci_loid")
#define OMNG_LOID_ENVNAME(i) ((i) ? "omci_lpwd" : "omci_loid")

/* raw = the TRIMMED text; out (>= OMNG_LOID_MAX + 1 bytes) is written only for OMNG_LOID_CONFIG */
static inline unsigned char omng_loid_config(const char *raw, unsigned len, char *out)
{
	unsigned n = 0, i;
	if (!raw[0])
		return OMNG_LOID_ENV;
	while (n < len && raw[n]) {
		if ((unsigned char)raw[n] & 0x80u)
			return OMNG_LOID_REFUSED;
		n++;
	}
	for (i = 0; i < n && raw[i] != '\n'; i++)
		out[i] = raw[i];
	out[i] = 0;
	return OMNG_LOID_CONFIG;
}

#endif
