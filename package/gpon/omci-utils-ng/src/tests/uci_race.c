/* SPDX-License-Identifier: GPL-2.0-only */
/*@ uci_race.c — ONE ucf_commit_ops transaction on package "gpon" (confdir ./cfg, savedir ./save), for
 * tests/uci_race.sh (REVIEW_RT_ENV U1 regression, after W487's u1/uci_race.c). argv: <section> <option> <value> */
#include "base/base.h"
#include "arena/arena.h"
#include "ucf/ucf.h"
#include <stdio.h>
#include "ucf/ucf.h"

static u8 mem[256 * 1024] __attribute__((aligned(8)));

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc < 4) return 2;
	struct ucf_dirs d = { "cfg", "save" };
	struct ucf_op op = { UCF_SET, argv[1], argv[2], argv[3] };
	struct arena a;
	arena_init(&a, mem, sizeof mem);
	bool ch = false;
	int r = ucf_commit_ops("gpon", &op, 1, &d, &a, &ch);
	dprintf(1, "commit %s.%s=%s rc=%d changed=%d\n", argv[1], argv[2], argv[3], r, ch);
	return r ? 1 : 0;
}
