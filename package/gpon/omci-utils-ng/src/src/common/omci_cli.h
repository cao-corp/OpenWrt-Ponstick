/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omci_cli.h — the contract of OUR omcid's `cli` method (W914, TASKS #658 D3: omcid has ONE transport), shared by the daemon
 * (src/omcid: sysglue/ubus_glue.c parses it, omcid_ubusapi.c answers it) and its front ends (src/pipes/omci_cli_call.c: omci_pipe,
 * omci_simulate). stdint-free on purpose: the macros only.
 *
 * stock2 served its command-line commands (lib_cli 2.7.2 + the 46 of omcid) on a FIFO pair, /tmp/pipe/omci_0_{cmd,ack};
 * ours answers the same requests, through the same parser and in the same reply text, as ONE method of its ubus object:
 *
 *   ubus call omcid cli '{"line": "<request>"}'   -> {"ok": true, "text": "<the reply>"}
 *                                                 -> {"ok": true, "more": T, "left": N, "text": "<the first page>"}
 *   ubus call omcid cli '{"more": T}'             -> the next page (with "more" / "left" again until the last one)
 *   a refusal                                     -> {"ok": false, "error": E, "detail": D}   (E: invalid · busy · gone)
 *
 * line = the request as the pipe took it: one command line; more lines, separated by '\n', run in order and answer one reply
 * (lib_cli's rule); a trailing '\n' changes nothing. text = every byte the commands print. A reply longer than OMCI_CLI_PAGE
 * comes in pages: omcid keeps the rest of ONE long reply for OMCI_CLI_HOLD_MS after each page (a newer long reply replaces it;
 * a page asked for after that is "gone"). "busy" = omcid's request queue is full: nothing ran, ask again. */
#ifndef OMCI_CLI_H
#define OMCI_CLI_H

#define OMCI_CLI_OBJECT    "omcid"
#define OMCI_CLI_METHOD    "cli"
/*@ lib_cli read a request into a 64000-byte memset(0) buffer (SPEC_PIPES §1.2): 63999 bytes + the NUL */
#define OMCI_CLI_LINE_MAX  63999u
/* a page of text: under ubus's 1 MiB message (UBUS_MAX_MSGLEN) with room, mib.dump's default page size */
#define OMCI_CLI_PAGE      (256u * 1024u)
/* the whole reply omcid builds (the FIFO server's reply buffer: the largest measured reply, `mda` of the PPTP MIB, is 245,922 B) */
#define OMCI_CLI_REPLY_CAP (4u << 20)
#define OMCI_CLI_HOLD_MS   30000u

#endif
