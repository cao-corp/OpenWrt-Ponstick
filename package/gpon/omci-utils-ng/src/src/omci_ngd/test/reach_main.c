/* SPDX-License-Identifier: GPL-2.0-only */
/*@ reach_main.c — TEST LINK ONLY (TASKS #673, tools/no_fork_check.py): a program that is ONE applet and nothing else, linked like
 * omng (the applet's object, every OMNG_SHARED object, libng.a, libubus/libubox, --gc-sections), so the functions left in it are
 * the ones that applet can reach. REACH_MAIN = the applet's entry (src/omng/tool.mk: omng_<applet>_main; omci_ngd's by default).
 * Never shipped, never run. */
#ifndef REACH_MAIN
#define REACH_MAIN omng_omci_ngd_main
#endif
int REACH_MAIN(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp) { return REACH_MAIN(argc, argv, envp); }
