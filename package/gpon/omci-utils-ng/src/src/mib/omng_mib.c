/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_mib.c — the applet `omng mib …` (TASKS #520): runs /usr/bin/omci_mib with the same arguments.
 * The MIB viewer's producer is ucode (src/mib/mib.uc + omci_mib.uc: it reuses model.uc's client of omcid's API and its
 * adapter — one reader for the Connection Assistant's model and the viewer), so this applet only replaces itself with it
 * (execve, no fork): `omng mib --json` == `omci_mib --json`. rc 2 when omci_mib is not installed (a BROKEN PROBE, never an
 * empty success). W892 (TASKS #657 A5): omci_mib is in the optional package omci-utils-ng-assist — an absent program says
 * "not installed" and names the package; any other failure to run it says why. */
#include "base/base.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define OMCI_MIB "/usr/bin/omci_mib"

int main(int argc, char **argv, char **envp)
{
	static char name[] = "omci_mib";
	(void)argc;
	argv[0] = name;
	execve(OMCI_MIB, argv, envp);
	int e = errno;
	if (e == ENOENT)
		dprintf(2, "omng mib: the MIB viewer is not installed (" OMCI_MIB " is in the package omci-utils-ng-assist)\n");
	else
		dprintf(2, "omng mib: cannot run " OMCI_MIB ": %s\n", strerror(e));
	return 2;
}
