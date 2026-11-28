# sha512crypt — musl's SHA-512 crypt, imported

`crypt_sha512.c` is musl **1.2.6**'s `src/crypt/crypt_sha512.c`, from the toolchain's own source tarball
(`openwrt-build/openwrt/dl/musl-1.2.6.tar.gz`, sha256 of the upstream file
`7148156d195d9bef7eb57a1b2108439679a02372d0fac418004722513bd7b95c`). Its header says "public domain sha512 crypt
implementation"; musl as a whole is MIT (`../../LICENSES/musl-COPYRIGHT`). The toolchain builds the same text: OpenWrt's
`toolchain/musl/patches/901-crypt_size_hack.patch` only wraps it in `#ifdef CRYPT_SIZE_HACK`, and this image's toolchain is
configured without the size hack (`CONFIG_MUSL_DISABLE_CRYPT_SIZE_HACK=y`).

Changed, and nothing else (W1355, TASKS #792 O1):

| line | upstream | here | why |
|---|---|---|---|
| 1 | — | `/* SPDX-License-Identifier: MIT */` | the tree's licence check (`tools/spdx_check.py`) wants a third-party file's own id |
| 358 (357 upstream) | `char *__crypt_sha512(...)` | `char *crypt_sha512(...)` | the entry is a name of ours (`sha512crypt.h`), not libc's reserved internal one, which libc.a also defines |

It is compiled only through `sha512crypt.c` (which `#include`s it with two warnings relaxed). Proof that it is crypt()'s
routine: `src/agent/test/crypt_test.c` (`make test-agent`). Re-import = copy the file again, re-apply the two lines above,
update the sha256.
