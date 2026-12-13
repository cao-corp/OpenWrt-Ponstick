/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_rdebug.c — ME 158 ONU remote debug: the OLT's Set, ACCEPTED, NEVER EXECUTED, LOGGED (TASKS #622, DECISIONS D35,
 * user 2026-10-15 verbatim: "we should tell the OLT we are ok but never execute what the OLT wants. We log everything the
 * OLT wants to do."). The class itself (attributes, the empty reply table, the template-path init) stays in the misc
 * group (omcid_me_misc.c `me_ord`); its Set action is THIS function.
 *
 * stock2 (DATA, SPEC_misc_classes.md): me_update @0x42133d runs the Command (attribute 2) through the driver CLIs or
 * `popen` as root and keeps the output for the reply table (tbl_copy @0x4211cc) — a remote shell for whoever controls the
 * OLT (W774 §1). Ours: the Set is stored exactly as stock2's generic Set stores it (dp_set: the same answer, the same
 * stored bytes — ME 158 has no validate and no update in our class), the reply table stays empty (Get size 0, Get-Next
 * PARAM_ERR), and every Set is recorded: one syslog line with the command (printable-escaped, 25 bytes at most) and a
 * ring entry of /var/run/omci-ng/olt_requests.json (omcid_oltreq.h). OMCID-FIX(remote debug no exec) — its row in
 * port_scoping/omcid_build/OMCID_FIXES.md; DEVIATIONS §G "olt_remote_debug" (rewritten for D35).
 *
 * ⛔ NOTHING IS EXECUTED, and it is structural: the #pragma GCC poison below makes every exec / write / ioctl primitive a
 * compile error in this file, and test/omcid_test_misc.c pins at run time that a Set carrying a command reaches no seam of
 * the daemon (no driver ioctl, no env write, no reboot) and that class 158 has no update, validate or init that could.
 */
#include "omcid.h"
#include "omcid_misc.h"
#include "omcid_oltreq.h"
#include "io/io.h"
#include "proc/proc.h"
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#pragma GCC poison system popen execl execlp execle execv execvp execve fork vfork posix_spawn posix_spawnp
#pragma GCC poison fopen freopen open openat creat write pwrite fwrite unlink rename truncate ftruncate ioctl
#pragma GCC poison io_write_all io_write_str io_pwrite_all io_replace_file proc_spawn proc_capture
#pragma GCC poison omci_api_issue omci_api_issue_optic omci_api_issue_fd dev_issue dev_ctl
#pragma GCC poison env_set reboot

/* attribute layout (DATA, omcid_me_misc.c ord_attrs = the model): 1 Command format 1 B @0, 2 Command 25 B @1 */
#define RDEBUG_OFF_FMT 0u
#define RDEBUG_OFF_CMD 1u
#define RDEBUG_CMD_LEN 25u

enum omci_result omcid_rdebug_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				  struct omci_rsp *rsp)
{
	enum omci_result r = dp_set(ctx, mib, me, req, rsp);
	u16 mask = req->content_len >= 2 ? (u16)((u16)req->content[0] << 8 | req->content[1]) : 0u;
	/* recorded whatever the answer (the OLT asked): the values as stored after the Set */
	omcid_oltreq_rdebug(me->instance, mask, me->data[RDEBUG_OFF_FMT], me->data + RDEBUG_OFF_CMD, (u8)r);
	return r;
}
