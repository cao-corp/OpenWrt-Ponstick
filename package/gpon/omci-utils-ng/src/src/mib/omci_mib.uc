#!/usr/bin/ucode
// SPDX-License-Identifier: GPL-2.0-only
// omci_mib — the MIB viewer's producer on the command line (TASKS #520); `omng mib …` runs it (src/mib/omng_mib.c).
//
//   omci_mib [--json | --text | --list] [--share] [--build] [--force] [--key] [--cache PATH | --no-cache] [--quiet]
//
//   (default)     the MIB as English text (the cache is reused when its key still holds, else rebuilt and written)
//   --json        the whole document (/var/run/omci-ng/mib.json, port_scoping/omci_utils/STATUS_SCHEMA.md §17) on stdout
//   --text        English text (the default)
//   --list        the ME list only (class, instance, origin, flags): what may leave the unit without the user's consent
//   --share       the document for SHARING: every `secret` attribute and every identity value blanked (with --json / --text)
//   --build       build (or confirm) the cache and print nothing (the page's background rebuild; `--quiet` is implied)
//   --force       rebuild even when the cache key (MIB data sync, the ME list, MIB resets, injector runs) is unchanged
//   --key         print the cache key now and whether the cache holds it: rc 0 it does, 1 it does not (no build)
//   --cache PATH  where the document is kept (default /var/run/omci-ng/mib.json); --no-cache: neither read nor written
//   --root DIR    TESTS: a prefix for every FILE read or written (/proc, the template, /var/run/omci-ng/…); --trace PATH:
//                 the omci_trace program (default /usr/sbin/omci_trace); --ubus-socket PATH: ubusd's socket
// The MIB is read from OUR omcid's ubus API (mib.state + mib.dump; the only source since #658 W910).
// Memory (TASKS #636): the build holds one ME's objects at a time and the document as text (2.6-3.2 MB anonymous peak on the
// biggest tester MIB, 225 MEs, under qemu — `make test-mib-peak`; it was 5.4-8.3 MB);
// the process marks itself the OOM killer's first choice and waits for memory before it builds (mem_admit.uc).
// rc 0 done · 1 (--key) the cache is stale or absent · 2 BROKEN PROBE: no MIB (omcid's API did not answer `mib.state` /
// `mib.dump` — not running, no ubusd; the document is still printed, complete=false) · 3 usage ·
// 4 another build holds the lock (nothing written) · 5 deferred (W760): omcid's MIB was reset < 15 s ago (the API's quiet_ms)
// — so nothing was read and nothing written; the previous document is printed when there is one
// (cached, stale, settling) — ask again in settle_ms · 6 a BACKGROUND run (OMNG_MEM_BACKGROUND=1: the logger) not run, the unit
// short of memory (mem_admit.uc (4)) — nothing read, nothing written, nothing printed.
// READ-ONLY on omcid: `mib.state` / `mib.dump` on its API. Never writes the MIB.
'use strict';

// (--key reads two small things and builds nothing: no wait)
// TASKS #636 (W822): the on-demand tools' memory rule FIRST (OOM-first, one heavy tool at a time, admission on MemAvailable);
// ONE copy since #658 W910: mem_admit.uc beside the assistant's files
if (index(ARGV, '--key') < 0 && index(ARGV, '-h') < 0 && index(ARGV, '--help') < 0)
	loadfile('/usr/share/omci-ng/assist/mem_admit.uc')()('omci_mib');

const fs = require('fs');
const LIB = getenv('OMCI_MIB_LIB') ?? '/usr/share/omci-ng/assist/mib.uc';     // the environment: tests only
const MIB = loadfile(LIB)();

let fmt = 'text', opts = {}, share = false, build_only = false, key_only = false, quiet = false, a = ARGV, i = 0;
const USAGE = 'usage: omci_mib [--json | --text | --list] [--share] [--build] [--force] [--key] [--cache PATH | --no-cache] [--quiet]\n' +
	'       (tests: [--root DIR] [--trace PATH] [--ubus-socket PATH])\n';
// a usage error: named, rc 3 (rc 2 is "no MIB", which the logger and LuCI read — W855 keeps 3 here on purpose)
function usage(msg) {
	warn((msg ? 'omci_mib: ' + msg + '\n' : '') + USAGE);
	exit(3);
}
while (i < length(a)) {
	let o = a[i++];
	if (o == '--json') fmt = 'json';
	else if (o == '--text') fmt = 'text';
	else if (o == '--list') fmt = 'list';
	else if (o == '--share') share = true;
	else if (o == '--build') build_only = true;
	else if (o == '--force') opts.force = true;
	else if (o == '--key') key_only = true;
	else if (o == '--quiet') quiet = true;
	else if (o == '--no-cache') opts.cache = null;
	else if (o == '--ubus-socket') {
		if (i >= length(a) || !length(a[i])) usage(o + ' needs a path');
		opts.ubus_socket = a[i++];
	}
	else if (o == '--cache' || o == '--root' || o == '--trace') {
		if (i >= length(a) || !length(a[i])) usage(o + ' needs a path');
		opts[substr(o, 2)] = a[i++];
	}
	else if (o == '-h' || o == '--help') { print(USAGE); exit(0); }   // W855: the help on stdout, rc 0 (it was a usage error, rc 3)
	else usage('unknown argument ' + o);
}
if (key_only && (build_only || share || opts.force)) usage('--key takes no other mode');
let self = int(fs.readlink('/proc/self') ?? '');
opts.pid = (type(self) == 'int') ? self : 0;

if (key_only) {
	let k = MIB.key(opts), c = MIB.cached(opts);
	if (k.error) { warn('omci_mib: ' + k.error + '\n'); exit(k.settling ? 5 : 2); }
	let same = !!(c && c.mib && c.mib.complete && c.mib.cache_key == k.key);
	print(sprintf('%s %s\n', k.key, same ? 'cached' : (c ? 'stale' : 'none')));
	exit(same ? 0 : 1);
}

// the document as TEXT (TASKS #636, W822): every format below works on it one ME at a time — the whole MIB is never held as
// ucode objects (that was 5.6-8.3 MB on the biggest tester MIB; the OOM killer's choice on 2026-10-18)
let r = MIB.produce(opts);
let s = r.status;
if (s.busy) { if (!quiet && !build_only) warn('omci_mib: another build is running; nothing written\n'); exit(4); }
if (!build_only && !quiet) {
	let t = r.text;
	if (share) t = MIB.share(t);
	if (fmt == 'json') print(t, '\n');
	else if (fmt == 'list') print(sprintf('%J\n', MIB.list(t)));
	else print(MIB.text(t));
}
exit(s.settling ? 5 : (s.complete ? 0 : 2));
