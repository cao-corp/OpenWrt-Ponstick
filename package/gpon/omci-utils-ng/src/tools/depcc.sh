#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# depcc.sh [--flat DIR] [--target T] CC [ARG…] — run one compile command and have the COMPILER write the files it read into
# OUT.d, OUT being the command's `-o OUT`, as make rules (`OUT: src.c hdr.h …`, and `hdr.h:` so a deleted header is no error,
# -MP; and `src.c:`, below), for the Makefile to read. Every program and object of omci-utils-ng is built this way (the Makefile: `$(BH)/%:
# override HOSTCC` and `$(BM)/%: override CC`, `-include` of the .d files), so no rule lists a header by hand (W1334 T6: hand
# lists missed headers in 21 of 46 host helpers, which then went stale silently; 2026-11-30: a field added mid-struct in
# omng_board.h left the MIPS objects whose hand lists missed it reading every later field one place off).
#
# --flat DIR: OUT lies below DIR (build/mips/obj/lib/str/str.o): the file is DIR/<OUT's path below DIR, each / a ,>.d
# (build/mips/obj,lib,str,str.o.d), so the Makefile reads ONE directory's listing, never a walk of the build tree's
# subdirectories (the suites record a directory listing a row reads as an input; only the build dirs' top listings are not).
# An OUT not below DIR gets OUT.d.
# --target T: the rules name T, the make target the command builds, instead of OUT — a recipe that compiles into `$@.full` and
# strips it into `$@`, or compiles several files (`-o one.o` each) that become `$@` (omng's applets): make must rebuild T.
#
# Why not -MMD -MP: a program here is ONE command that compiles several sources and links them, and -MMD has each source's
# compile REWRITE the one dependency file — only the last source's headers survive. GCC's DEPENDENCIES_OUTPUT="FILE TARGET"
# is the same output (-MM's set: system headers left out) but APPENDS, one rule per source.
# The file is written under a temporary name and renamed only when the command succeeds; on a failure the output is removed
# too, so a target can never sit newer than its sources without its dependency file. A command without `-o OUT` (a -MM, -E
# or -print-* run), or one that compiles no source (a link of objects and archives), is run unchanged. Limits: `-o OUT` as
# two words (not `-oOUT`); OUT without spaces; a source is an argument ending in .c, .S, .s, .cc or .cpp; a compiler that
# honours DEPENDENCIES_OUTPUT (GCC; clang too).
flat=
target=
while :; do
	case $1 in
	--flat) flat=${2%/}; shift 2 ;;
	--target) target=$2; shift 2 ;;
	*) break ;;
	esac
done
out=
prev=
src=
for a in "$@"; do
	[ "$prev" = -o ] && out=$a
	case $prev:$a in
	-o:*) ;;
	*.c|*.S|*.s|*.cc|*.cpp) src="$src $a" ;;
	esac
	prev=$a
done
[ -n "$out" ] && [ -n "$src" ] || exec "$@"
dep=$out.d
if [ -n "$flat" ]; then
	case $out in
	"$flat"/*) dep=$flat/$(printf '%s' "${out#"$flat"/}" | tr / ,).d ;;
	esac
fi
tmp=$dep.tmp.$$
rm -f "$tmp"
rc=0
DEPENDENCIES_OUTPUT="$tmp ${target:-$out}" "$@" -MP || rc=$?
if [ "$rc" -eq 0 ] && [ ! -s "$tmp" ]; then
	echo "depcc.sh: the compiler wrote no dependency file for $out (does it honour DEPENDENCIES_OUTPUT?)" >&2
	rc=1
fi
# -MP's empty rules cover the headers, not the sources: one for each source too, so a source deleted with its line in the
# Makefile rebuilds the target (its new command rewrites this file) instead of stopping make ("No rule to make target")
[ "$rc" -eq 0 ] && for a in $src; do printf '%s:\n' "$a"; done >> "$tmp"
if [ "$rc" -ne 0 ]; then
	rm -f "$tmp" "$out"
	exit "$rc"
fi
mv -f "$tmp" "$dep"
