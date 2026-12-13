/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sha512crypt.h — SHA-512 crypt ("$6$"), the one password hash omng makes (the agent's HTTP login tokens, src/agent/ag_auth.c)
 * (PURE: host tests too).
 * Why ours: musl's crypt() dispatches on the setting's prefix, so a static program calling it links all five of its algorithms
 * (DES, MD5, blowfish, SHA-256 and SHA-512 crypt: ~23 KB of the first four in omng) to make one "$6$" hash; the routine itself
 * is not public. This is musl 1.2.6's src/crypt/crypt_sha512.c (crypt_sha512.c beside this file: its entry renamed, an SPDX
 * line added — README.md there), the routine crypt() runs for every "$6$" setting and the one rpcd's crypt() checks the token
 * with; src/agent/test/crypt_test.c (make test-agent) pins it to crypt()'s bytes and to an independent implementation's. */
#ifndef LIB_SHA512CRYPT_H
#define LIB_SHA512CRYPT_H

/* crypt()'s own output buffer size (musl src/crypt/crypt.c): the longest "$6$rounds=N$<16>$<86>" fits */
#define SHA512CRYPT_OUT 128u

/* key: a C string (refused when longer than 256 bytes); setting: "$6$[rounds=N$]salt[$]"; output: SHA512CRYPT_OUT bytes.
 * Returns output holding the hash, or the constant "*" when the key or the setting is refused or the routine's built-in self-test
 * fails — never NULL; a caller tests for the "$6$" prefix. */
char *crypt_sha512(const char *key, const char *setting, char *output);

#endif
