/* SPDX-License-Identifier: GPL-2.0-only */
/*@ line_test.c — omng_line_leave's decision table on a fake driver (TASKS #672 (3), #688): which driver calls each leave makes,
 * in which order, with which bytes, what it says it did (res.dg), and the reader of omcid's published decision. `make test-line` runs it on the host and on MIPS under qemu. Each check names the rule it
 * pins (omng_line.h); a mutant of the source that breaks a rule fails the check that names it (line_mutants in tool.mk). */
#include "base/base.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "omng_line.h"
#include "omng_status.h"

struct fake {
	u32 o_state, onu_id;
	int fail_req;          /* a request answered -1 (0 = none) */
	u32 line;              /* the line flag the driver holds */
	bool stuck_on;         /* LINE_ENABLE_SET 0 answers 0 but the flag stays 1 */
	char log[512];         /* the calls, in order */
	u8 sent[13];
	u32 slept;
};

static int fk_ioctl(void *user, u32 req, void *buf, u32 len)
{
	struct fake *f = user;
	char t[48];
	snprintf(t, sizeof t, "%08x ", req);
	strncat(f->log, t, sizeof f->log - strlen(f->log) - 1);
	if ((int)req == f->fail_req) return -1;
	switch (req) {
	case OMNG_LINE_FIO_PLOAM_STATE_GET: { u32 *s = buf; s[0] = f->o_state; s[1] = 4; s[2] = 9; return len == 12 ? 0 : -22; }
	case OMNG_LINE_FIO_GTC_STATUS_GET: {
		u8 *b = buf;
		if (len != OMNG_LINE_GTC_STATUS_SIZE) return -22;
		memset(b, 0xaa, len);                            /* every other field non-zero: the offset must be the one */
		b[28] = (u8)(f->onu_id >> 24); b[29] = (u8)(f->onu_id >> 16); b[30] = (u8)(f->onu_id >> 8); b[31] = (u8)f->onu_id;
		return 0;
	}
	case OMNG_LINE_FIO_GTC_PLOAM_SEND: if (len != 13) return -22; memcpy(f->sent, buf, 13); return 0;
	case OMNG_LINE_FIO_LINE_ENABLE_SET: if (len != 4) return -22; if (!f->stuck_on) f->line = *(u32 *)buf; return 0;
	case OMNG_LINE_FIO_LINE_ENABLE_GET: *(u32 *)buf = f->line; return len == 4 ? 0 : -22;
	}
	return -22;
}

static void fk_sleep(void *user, u32 ms) { ((struct fake *)user)->slept += ms; }

static int fails;
static void expect(bool ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) fails++;
}

static struct omng_line_res run(struct fake *f, enum omng_line_why why, bool dg)
{
	struct omng_line_ops ops = { fk_ioctl, fk_sleep, f };
	struct omng_line_res r;
	f->line = f->line ? f->line : 1;
	omng_line_leave(&ops, why, dg, &r);
	return r;
}

int main(void)
{
	char want[256];
	/*@ 1. a re-registration = 7.5.1's leave: the line off and read back, nothing else — whatever the caller passes. With the
	 *    persona's decision OFF (ma5671a_own) and ON (the FGW6, no persona), in O5 with an ONU-ID: no PLOAM read, no Dying_Gasp,
	 *    no wait (TASKS #688, W1107: on the MEO Nokia OLT a Dying_Gasp before a quick return delayed re-admission) */
	struct omng_line_res r;
	snprintf(want, sizeof want, "%08x %08x ", OMNG_LINE_FIO_LINE_ENABLE_SET, OMNG_LINE_FIO_LINE_ENABLE_GET);
	for (int dg = 0; dg <= 1; dg++) {
		struct fake f = { .o_state = 5, .onu_id = 7 };
		r = run(&f, OMNG_LINE_REREGISTER, dg);
		expect(!strcmp(f.log, want) && r.line_off && f.line == 0 && !r.gasp_sent && r.rc == 0 && f.slept == 0 &&
		       r.dg == OMNG_LINE_DG_OFF && r.o_state == -1 && strstr(f.log, "800d030d") == NULL,
		       dg ? "re-registration, the persona announces (FGW6 / none), in O5: NO Dying_Gasp — line off + read back only (W1107)"
		          : "re-registration, the persona sends none: line off + read back, no PLOAM, no wait (W967 Q2)");
	}
	/* 2. Dying_Gasp off, reboot / upgrade: no driver call at all (the SoC reset stops the light, as on stock) */
	for (int w = OMNG_LINE_REBOOT; w <= OMNG_LINE_UPGRADE; w++) {
		struct fake g = { .o_state = 5, .onu_id = 7 };
		r = run(&g, (enum omng_line_why)w, false);
		expect(g.log[0] == 0 && g.line == 1 && r.rc == 0, w == OMNG_LINE_REBOOT ? "Dying_Gasp off, reboot: no driver call"
										 : "Dying_Gasp off, upgrade: no driver call");
	}
	expect(OMNG_LINE_DYING_GASP_NO_PERSONA == true, "Dying_Gasp is ON when no persona decides (TASKS #688)");
	/* 3. Dying_Gasp on, in O5: state, ONU-ID, ONE send {id, 3, 0 x10, repeat 3}, the grace, then the line off — a reboot and an
	 *    upgrade (a re-registration never: 1.) */
	for (int w = OMNG_LINE_REBOOT; w <= OMNG_LINE_UPGRADE; w++) {
		struct fake g = { .o_state = 5, .onu_id = 0x2a };
		r = run(&g, (enum omng_line_why)w, true);
		snprintf(want, sizeof want, "%08x %08x %08x %08x %08x ", OMNG_LINE_FIO_PLOAM_STATE_GET, OMNG_LINE_FIO_GTC_STATUS_GET,
			 OMNG_LINE_FIO_GTC_PLOAM_SEND, OMNG_LINE_FIO_LINE_ENABLE_SET, OMNG_LINE_FIO_LINE_ENABLE_GET);
		u8 msg[13] = { 0x2a, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3 };
		char what[96];
		snprintf(what, sizeof what, "Dying_Gasp in O5 (%s): send x3, %u ms, line off", omng_line_why_name((enum omng_line_why)w),
			 OMNG_LINE_DG_GRACE_MS);
		expect(!strcmp(g.log, want) && !memcmp(g.sent, msg, 13) && g.slept == OMNG_LINE_DG_GRACE_MS && r.gasp_sent &&
		       r.onu_id == 0x2a && r.line_off && r.rc == 0 && r.dg == OMNG_LINE_DG_SENT, what);
	}
	/*@ 4. Dying_Gasp on, not in O5: nothing is sent (it would never reach the OLT, W967 §1.3); a reboot does nothing more */
	struct fake h = { .o_state = 1, .onu_id = 0x2a };
	r = run(&h, OMNG_LINE_REBOOT, true);
	expect(!r.gasp_sent && h.line == 1 && r.rc == 0 && h.slept == 0 && strstr(h.log, "800d030d") == NULL &&
	       r.dg == OMNG_LINE_DG_NOT_O5, "reboot with Dying_Gasp on, not in O5: not sent, said so, line untouched");
	/* 5. no ONU-ID (255): nothing sent */
	struct fake k = { .o_state = 5, .onu_id = 255 };
	r = run(&k, OMNG_LINE_REBOOT, true);
	expect(!r.gasp_sent && k.line == 1 && r.dg == OMNG_LINE_DG_NO_ONU_ID, "ONU-ID 255 (unassigned): no Dying_Gasp");
	/* 6. failures are reported, never hidden */
	struct fake m = { .o_state = 5, .onu_id = 1, .stuck_on = true };
	r = run(&m, OMNG_LINE_REREGISTER, false);
	expect(r.line_asked && !r.line_off && r.rc < 0, "the line reads back ON: reported (rc < 0, line_off false)");
	struct fake n = { .o_state = 5, .onu_id = 1, .fail_req = (int)OMNG_LINE_FIO_LINE_ENABLE_SET };
	r = run(&n, OMNG_LINE_REREGISTER, false);
	expect(!r.line_asked && r.rc == -1, "LINE_ENABLE_SET refused: rc carries the driver's answer");
	struct fake p = { .o_state = 5, .onu_id = 1, .fail_req = (int)OMNG_LINE_FIO_GTC_PLOAM_SEND };
	r = run(&p, OMNG_LINE_REBOOT, true);
	expect(!r.gasp_sent && !r.line_asked && p.line == 1 && r.rc == -1 && p.slept == 0 && r.dg == OMNG_LINE_DG_SEND_FAILED,
	       "reboot, send refused: no wait, said so, the line left to the reset (rc carries the driver's answer)");
	struct fake q = { .o_state = 5, .onu_id = 1, .fail_req = (int)OMNG_LINE_FIO_PLOAM_STATE_GET };
	r = run(&q, OMNG_LINE_REBOOT, true);
	expect(!r.gasp_sent && !r.line_asked && r.dg == OMNG_LINE_DG_NO_STATE && strstr(q.log, "800d030d") == NULL,
	       "reboot, PLOAM state unreadable: no Dying_Gasp, said so, the line left to the reset");
	/* 7. the outcome words (the status documents' dying_gasp_result) and the texts */
	expect(!strcmp(omng_line_dg_word(OMNG_LINE_DG_OFF), "off") && !strcmp(omng_line_dg_word(OMNG_LINE_DG_SENT), "sent") &&
	       !strcmp(omng_line_dg_word(OMNG_LINE_DG_NOT_O5), "not_in_o5") &&
	       !strcmp(omng_line_dg_word(OMNG_LINE_DG_NO_ONU_ID), "no_onu_id") &&
	       !strcmp(omng_line_dg_word(OMNG_LINE_DG_NO_STATE), "state_unreadable") &&
	       !strcmp(omng_line_dg_word(OMNG_LINE_DG_SEND_FAILED), "send_failed") && !omng_line_dg_text(OMNG_LINE_DG_OFF)[0] &&
	       strstr(omng_line_dg_text(OMNG_LINE_DG_SENT), "Dying_Gasp sent"), "the outcome words and texts");
	/*@ 8. omcid's published decision (W1334 part R1: the row `dying_gasp` of persona.cells[], its in_force.value — the one
	 * carrier, §5.6; persona.json our renderer's compact text). A row of another cell before it; `model` says the other word,
	 * so a reader of the wrong half is caught */
#define DG_HEAD "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"version\":\"v\",\"pid\":3,\"persona\":{\"name\":\"x\",\"cells\":[" \
	"{\"id\":\"vendor_id\",\"model\":{\"class\":\"diagnostic\",\"value\":\"off\"},\"owner\":null,\"in_force\":{\"class\":" \
	"\"diagnostic\",\"value\":\"HWTC\",\"hex\":\"48575443\",\"from\":\"model\"},\"same\":null,\"runs\":null}"
#define DG_ROW(m, v) ",{\"id\":\"dying_gasp\",\"model\":{\"class\":\"diagnostic\",\"value\":\"" m "\",\"hex\":null,\"state\":" \
	"\"value\",\"source\":\"module\",\"words\":\"Announce it\",\"inferred\":null},\"owner\":null,\"in_force\":{\"class\":" \
	"\"diagnostic\",\"value\":\"" v "\",\"hex\":null,\"from\":\"model\"},\"same\":null,\"runs\":null}"
#define DG_TAIL "],\"facts\":[]},\"uptime_s\":1,\"updated_s\":2}\n"
	static const char d_on[] = DG_HEAD DG_ROW("off", "on") DG_TAIL;
	static const char d_off[] = DG_HEAD DG_ROW("on", "off") DG_TAIL;
	static const char d_norow[] = DG_HEAD DG_TAIL;
	static const char d_noword[] = DG_HEAD DG_ROW("on", "maybe") DG_TAIL;
	static const char d_corrupt[] = DG_HEAD ",{\"id\":\"x\",\"in_force\":{\"value\":\"\\q\"}}" DG_ROW("on", "on") DG_TAIL;
	static const char d_old[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"pid\":3,\"persona\":{\"dying_gasp\":false}}\n";
	static const char d_other[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"omci_ngd\",\"persona\":{\"cells\":[{\"id\":\"dying_gasp\","
		"\"in_force\":{\"value\":\"off\"}}]}}\n";
	expect(omng_line_doc_dying_gasp(d_on, sizeof d_on - 1) == 1, "doc: the row dying_gasp in force on -> 1");
	expect(omng_line_doc_dying_gasp(d_off, sizeof d_off - 1) == 0,
	       "doc: the row in force off -> 0 (its model half says on: the decision is in_force's)");
	expect(omng_line_doc_dying_gasp(d_norow, sizeof d_norow - 1) == OMNG_LINE_DOC_NO_ROW, "doc: no row dying_gasp -> no decision");
	expect(omng_line_doc_dying_gasp(d_noword, sizeof d_noword - 1) == OMNG_LINE_DOC_NO_ROW, "doc: a row neither on nor off -> no decision");
	expect(omng_line_doc_dying_gasp(d_old, sizeof d_old - 1) == OMNG_LINE_DOC_NO_ROW,
	       "doc: the retired member persona.dying_gasp is no decision (read by nothing)");
	expect(omng_line_doc_dying_gasp(d_other, sizeof d_other - 1) == OMNG_LINE_DOC_BAD, "doc: not omcid's document -> bad");
	expect(omng_line_doc_dying_gasp(d_corrupt, sizeof d_corrupt - 1) == OMNG_LINE_DOC_BAD,
	       "doc: a document whole in shape but not JSON (a bad escape before the row) -> bad, no decision");
	expect(omng_line_doc_dying_gasp(d_off, sizeof d_off - 20) == OMNG_LINE_DOC_BAD && omng_line_doc_dying_gasp(NULL, 0) == OMNG_LINE_DOC_BAD,
	       "doc: a cut document (the row before the cut) or none -> bad, no decision");
#if defined(__mips__)
	/*@ 9. W1408 / W1334 part R1 (the reader's buffer is the document's bound, omng_status.h OMNG_PERSONA_DOC_MAX): a persona.json
	 * at its bound — OMNG_PERSONA_DOC_MAX - 1 bytes, `cells` its LAST member and the row dying_gasp its LAST row, off — is read
	 * whole and says off (the time of that read printed); one byte more is no document (the no-persona value ON, its reason
	 * said); no file -> ON, its reason said */
	{
		static char big[OMNG_PERSONA_DOC_MAX + 1];
		static const char head[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"version\":\"v\",\"pid\":3,\"persona\":{\"pad\":\"",
				  tail[] = "\"," "\"cells\":[{\"id\":\"vendor_id\",\"in_force\":{\"value\":\"HWTC\"}}" DG_ROW("on", "off")
					   "]},\"uptime_s\":1,\"updated_s\":2}\n";
		const char *path = "/tmp/line_test_persona.json", *why = "x";
		bool off_ok = false, over_on = false, none_on = false;
		long us = -1;
		for (u32 extra = 0; extra < 2; extra++) {
			u32 len = OMNG_PERSONA_DOC_MAX - 1u + extra;
			FILE *f;
			memset(big, 'p', len);
			memcpy(big, head, sizeof head - 1);
			memcpy(big + len - (sizeof tail - 1), tail, sizeof tail - 1);
			if (!(f = fopen(path, "wb")) || fwrite(big, 1, len, f) != len) {
				if (f)
					fclose(f);
				break;
			}
			fclose(f);
			if (!extra) {
				struct timespec t0, t1;
				clock_gettime(CLOCK_MONOTONIC, &t0);
				off_ok = !omng_line_dying_gasp_wanted(path, &why) && !why;
				clock_gettime(CLOCK_MONOTONIC, &t1);
				us = (long)((t1.tv_sec - t0.tv_sec) * 1000000L + (t1.tv_nsec - t0.tv_nsec) / 1000L);
			} else
				over_on = omng_line_dying_gasp_wanted(path, &why) == OMNG_LINE_DYING_GASP_NO_PERSONA && why &&
					  strstr(why, "larger");
		}
		remove(path);
		none_on = omng_line_dying_gasp_wanted(path, &why) == OMNG_LINE_DYING_GASP_NO_PERSONA && why &&
			  strstr(why, "no identity document");
		printf("line_test: a persona.json at its bound (%u B, the row at its end) read and walked in %ld us (static buffer %u B)\n",
		       OMNG_PERSONA_DOC_MAX - 1u, us, OMNG_PERSONA_DOC_MAX);
		expect(off_ok, "reader: a persona.json at its bound (OMNG_PERSONA_DOC_MAX - 1 bytes), the row dying_gasp off at its end, "
		       "is read whole and decides (no reason handed back)");
		expect(over_on, "reader: one byte past the bound is no document: the no-persona value, its reason said");
		expect(none_on, "reader: no document: the no-persona value, its reason said");
	}
#endif
	struct omng_line_res z;
	expect(omng_line_leave(NULL, OMNG_LINE_REREGISTER, false, &z) < 0, "no ops: refused");
	printf("line_test: %s (%d failed)\n", fails ? "FAIL" : "PASS", fails);
	return fails ? 1 : 0;
}
