# Licences in omci-utils-ng

| what | licence | where it is stated |
|---|---|---|
| everything in this tree not listed below | GPL-2.0-only | `../LICENSE` (the GNU GPL version 2 text); every source file's first line (the second after a shebang): `SPDX-License-Identifier: GPL-2.0-only` |
| `src/slot_inspect/xz-embedded/` (the XZ decompressor from Linux `lib/xz/`, linked into `omng` for `slot_inspect`) | 0BSD | `xz-embedded-0BSD`; each file's own SPDX line |
| `lib/sha512crypt/crypt_sha512.c` (musl 1.2.6's SHA-512 crypt, imported: `lib/sha512crypt/README.md` names the two lines changed) | MIT (its own header: public domain) | `musl-COPYRIGHT`; the file's own SPDX line |
| musl (the C library, linked statically into `omng`, dynamically into `omcid` and `omci_ngd`) | MIT | `musl-COPYRIGHT` — musl is not in this tree (but for the imported file above); its notice is here because `omng` carries musl code |

`lib/gpon/gpon.h` re-expresses constants and structure layouts of the GPON drivers' ioctl ABI (Lantiq/Intel headers under BSD/GPL dual licence) as plain constants; no code is copied.

Data files (test fixtures and goldens, JSON, rules, MIB templates, UCI configs, documentation) carry no per-file line; `../LICENSE` covers them.

`tools/spdx_check.py` (run by `make check`) fails a source file without its line, a third-party file without its own id, and any file it cannot classify.
