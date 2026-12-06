// SPDX-License-Identifier: GPL-2.0-only
// mem_admit.uc — the on-demand tools' MEMORY RULE (TASKS #636, W822), ONE copy (#658 F23, W910: it was three identical copies,
// one in each tool). Installed at /usr/share/omci-ng/assist/mem_admit.uc; omci_mib and omci_assist run
//   loadfile('/usr/share/omci-ng/assist/mem_admit.uc')()('<tool name>')
// FIRST, before they load anything heavy. -> the seconds it waited for memory.
// (1) The process is the OOM killer's FIRST choice (oom_score_adj 1000; raising it needs no privilege): a burst that runs the
// unit out of memory ends a tool's run, never a daemon. (2) ONE AT A TIME: the three tools peak at ~3-6 MB each (W822's qemu
// peaks), so they take an exclusive flock on /var/run/omci-ng/heavy.lock, held until the process exits (the handle is kept in
// global.OMNG_MEM_LOCK), waiting up to 120 s for it. (3) ADMISSION: then MemAvailable must be >= 14 MiB (a peak + 8 MiB for
// everything else); below that the tool waits, 1 s at a time, up to 30 s. After either wait it runs anyway — rule (1) covers it.
// (4) A BACKGROUND run (W1436 part MEM): a caller that runs a tool for itself, not for a person — the logger, pon_watch, which
// puts OMNG_MEM_BACKGROUND=1 in every child's environment — waits for memory at most BG_WAIT_S and then does NOT run: one line
// on stderr and exit BG_EXIT (6: no tool that loads this uses it — omci_mib 0-5, omci_assist 0-2). On a unit already short of
// memory the diagnostic run is what pushes it further (a tester's r684 unit, idling near 16 MB MemAvailable, reset by watchdog
// ~150 s after a rejoin while the logger's tool runs followed the MIB's settling); the caller tries again later.
// BG_WAIT_S = 10 fits inside the logger's shortest deadline for such a run (the assistant's, 20 s) with the run itself; the
// logger serves its own memory yield while it waits, so memory it gives back counts here. A person's run (no variable) is
// unchanged: it still runs after the wait. The lock wait (2) is the same for both.
// Under a burst (the MIB page, an engine tick, a firewall reload and LuCI at once — mem_burst.py) the tools no longer grow
// together into the page-cache thrash that starved procd's watchdog feed (the spare, 2026-10-18 and 2026-10-19). (No tool starts
// another since #658 W910 — omci_assist builds the model in its own process — so the OMNG_MEM_ADMITTED exemption for such a
// child is gone with that child.)
// Tests: OMNG_HEAVY_LOCK (the lock's path), OMNG_MEMINFO, OMNG_MEM_WAIT_S (it replaces either wait) (mib_test.py `mem rule`).
'use strict';
const fs = require('fs');
const BG_WAIT_S = 10, BG_EXIT = 6;            // (4); BG_EXIT = pon_watch.c TOOL_MEM_SHORT — change both or neither

return function(name) {
	fs.writefile('/proc/self/oom_score_adj', '1000');
	const lp = getenv('OMNG_HEAVY_LOCK') ?? '/var/run/omci-ng/heavy.lock';
	const bg = getenv('OMNG_MEM_BACKGROUND') == '1';
	const src = getenv('OMNG_MEMINFO') ?? '/proc/meminfo', wait = int(getenv('OMNG_MEM_WAIT_S') ?? (bg ? BG_WAIT_S : 30));
	const lock = fs.open(lp, 'a');                 // (no directory, as in a test box: no lock)
	global.OMNG_MEM_LOCK = lock;                  // held until the process exits
	if (lock) {
		for (let k = 0; !lock.lock('xn'); k++) {
			if (k == 0) warn(sprintf('%s: waiting for another omci tool to finish\n', name));
			if (k >= 240) { warn(sprintf('%s: another omci tool still runs after 120 s: running anyway\n', name)); break; }
			sleep(500);
		}
	}
	for (let t = 0; ; t++) {
		const m = match(fs.readfile(src) ?? '', /MemAvailable: *([0-9]+) kB/);
		if (!m || int(m[1]) >= 14336) return t;
		if (t == 0) warn(sprintf('%s: waiting for memory (MemAvailable %d kB, below 14336 kB)\n', name, int(m[1])));
		if (t >= wait && bg) {
			warn(sprintf('%s: not run: the unit is short of memory (MemAvailable %d kB after %d s, below 14336 kB); ' +
			             'this background run is tried again later\n', name, int(m[1]), t));
			exit(BG_EXIT);
		}
		if (t >= wait) { warn(sprintf('%s: still MemAvailable %d kB after %d s: running anyway\n', name, int(m[1]), t)); return t; }
		sleep(1000);
	}
};
