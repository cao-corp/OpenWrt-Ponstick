#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# depcc.sh CC [ARG…] — run one compile command and have the COMPILER write the files it read into OUT.d, OUT being the
# command's `-o OUT`, as make rules (`OUT: src.c hdr.h …`, and `hdr.h:` so a deleted header is no error, -MP), for the
# Makefile to read (`-include $(BH)/*.d`). The host helpers are built this way (Makefile, `$(BH)/%: override HOSTCC`), so no
# rule lists a header by hand (W1334 T6: hand lists missed headers in 21 of 46 helpers, which then went stale silently).
#
# Why not -MMD -MP: a helper is ONE command that compiles several sources and links them, and -MMD has each source's compile
# REWRITE the one dependency file — only the last source's headers survive. GCC's DEPENDENCIES_OUTPUT="FILE TARGET" is the
# same output (-MM's set: system headers left out) but APPENDS, one rule per source.
# The file is written under a temporary name and renamed only when the command succeeds; on a failure the output is removed
# too, so a target can never sit newer than its sources without its dependency file. A command without `-o OUT` (a -MM or -E
# run) is run unchanged. Limits: `-o OUT` as two words (not `-oOUT`); OUT without spaces; a compiler that honours
# DEPENDENCIES_OUTPUT (GCC; clang too).
out=
prev=
for a in "$@"; do
	[ "$prev" = -o ] && out=$a
	prev=$a
done
[ -n "$out" ] || exec "$@"
tmp=$out.d.tmp.$$
rm -f "$tmp"
rc=0
DEPENDENCIES_OUTPUT="$tmp $out" "$@" -MP || rc=$?
if [ "$rc" -eq 0 ] && [ ! -s "$tmp" ]; then
	echo "depcc.sh: the compiler wrote no dependency file for $out (does it honour DEPENDENCIES_OUTPUT?)" >&2
	rc=1
fi
if [ "$rc" -ne 0 ]; then
	rm -f "$tmp" "$out"
	exit "$rc"
fi
mv -f "$tmp" "$out.d"
