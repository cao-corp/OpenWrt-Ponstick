/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ubus_fifo_bridge.c — TEST ONLY (W914): a /bin/ubus that answers `ubus -t S call omcid cli {"line": …}` from a lib_cli FIFO
 * server — the harness's fake omcid on /tmp/pipe/omci_0_{cmd,ack} (tools/vendor_exec_diff/cases/omci_simulate.py FakeOmcid). OUR
 * omci_simulate calls omcid's `cli` method (omcid has ONE transport since TASKS #658 D3); the vendor's omci_simulate writes the
 * FIFO itself. With this bridge in OUR chroot both reach the SAME fake server, which records the request bytes each sent —
 * the comparison's primary axis stays the bytes on the wire: the line, decoded as json-c reads the CLI's argument
 * (omng_json_member_str), is written to the FIFO verbatim (pipe_client.c pc_transact), and the server's reply is printed as the
 * image's ubus CLI prints the method's reply {"ok": true, "text": …} (libubox blobmsg_format_string's escapes).
 * A failed FIFO transaction exits 249, the CLI's timeout (256 - UBUS_STATUS_TIMEOUT when its stderr is no terminal).
 * `{"more": T}` is never asked here (no reply of the fake fills a page): it answers ok false, "gone". */
#include "pipe_client.h"
#include "../../common/omng_ubus.h"
#include "str/str.h"
#include "io/io.h"
#include <string.h>

int main(int argc, char **argv, char **envp);

static char g_line[64001], g_out[1u << 20], g_json[6u * (1u << 20) + 64u];

int main(int argc, char **argv, char **envp)
{
	static const char hex[] = "0123456789abcdef";
	struct pc_cfg c;
	strbuf sb;
	u32 ol = 0;
	long n;
	(void)envp;
	if (argc != 7 || strcmp(argv[1], "-t") || strcmp(argv[3], "call") || strcmp(argv[4], "omcid") || strcmp(argv[5], "cli")) {
		pc_say(2, "ubus_fifo_bridge: only `ubus -t S call omcid cli JSON`\n", NULL);
		return 2;
	}
	n = omng_json_member_str(argv[6], "line", g_line, sizeof g_line);
	sb_init(&sb, g_json, sizeof g_json);
	if (n < 0) {
		sb_puts(&sb, "{\n\t\"ok\": false,\n\t\"error\": \"gone\",\n\t\"detail\": \"the bridge keeps no pages\"\n}\n");
	} else {
		pc_cfg_init(&c, "omci", 0, "response", "OMCI_PIPE");
		c.out_buf = g_out;
		c.out_cap = sizeof g_out;
		c.out_len = &ol;
		if (pc_transact(&c, g_line, (u32)n) != 0)
			return 249;
		sb_puts(&sb, "{\n\t\"ok\": true,\n\t\"text\": \"");
		for (u32 i = 0; i < ol; i++) {
			unsigned char ch = (unsigned char)g_out[i];
			if (ch == '\b' || ch == '\n' || ch == '\t' || ch == '\r') {
				sb_putc(&sb, '\\');
				sb_putc(&sb, ch == '\b' ? 'b' : ch == '\n' ? 'n' : ch == '\t' ? 't' : 'r');
			} else if (ch == '"' || ch == '\\') {
				sb_putc(&sb, '\\');
				sb_putc(&sb, (char)ch);
			} else if (ch < 0x20) {
				sb_puts(&sb, "\\u00");
				sb_putc(&sb, hex[ch >> 4]);
				sb_putc(&sb, hex[ch & 15u]);
			} else {
				sb_putc(&sb, (char)ch);
			}
		}
		sb_puts(&sb, "\"\n}\n");
	}
	return io_write_all(1, g_json, sb.len) < 0 ? 1 : 0;
}
