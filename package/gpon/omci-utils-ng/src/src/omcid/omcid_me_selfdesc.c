/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_selfdesc.c — the OMCI self-description MEs 287 "OMCI", 288 "Managed entity", 289 "Attribute" of OUR omcid
 * (TASKS #375; 287 the framework branch, 288 / 289 coverage ledger §0 item 7).
 *
 * DATA (stock2 omcid md5 5a40144b, MIPS16e — port_scoping/scripts/mips16_dis.py):
 *   records 287 / 288 / 289: actions Get 0x42a44c + Get-next 0x42a6f0 (the generic table pair = omci_tbl_get /
 *     omci_tbl_get_next), no init / shutdown, record flags bit 0 = not uploaded; table-copy hooks 287 0x41f958, 288
 *     0x41b950, 289 0x410e70; 288 / 289 also carry per-attribute get handlers (below).
 *   287: attribute 1 "ME type table" (2-byte rows), attribute 2 "Message type table" (1-byte rows), both TBL; the copy hook
 *     0x41f958: attribute 1 -> 200 bytes, the 100 class ids of the class table 0x44f670 in its order (class 157 listed
 *     twice); attribute 2 -> the 22 message types {4, 6, 8, 9, 11..28}.
 *   the instances: there are NONE in the MIB — msg_handle serves a request that finds no instance from a TRANSIENT ME
 *     (60 bytes zeroed on its stack, the class pointer from 0x40be04): 287 only instance 0 (@0x4096de-0x409706); 288 an
 *     instance equal to a class id of the class table 0x44f670..0x44f800 (@0x409708-0x409736); 289 an instance
 *     (attr << 12) | class whose class is in the table and whose descriptor record + attr * 88 has a non-zero prop word
 *     (@0x409738-0x409774 — the nibble is 0-based: 0 = attribute 1, the getters index the same descriptor). A 287 / 288
 *     miss goes on with the zeroed ME, whose NULL class trips the assert of me_action_handler_get 0x40ac26 ('me_class',
 *     omci_me.c:363) — the daemon aborts; a 289 miss falls through to the normal lookup (@0x4098e3: unknown instance).
 * The 287 table CONTENTS are the equipment group's omcid_selfdesc_* (omcid_me_equip.c, with its
 * OMCID-FIX(me type table dup): 157 once, so ours is 198 bytes where stock2's is 200). The transient ME is the dispatcher's (omcid_dispatch.c,
 * omcid_selfdesc_transient). The record data the model lacks (access, support, alarm list, code points) is generated
 * from stock2's file into omcid_selfdesc_tbl.c (gen_selfdesc.py).
 */
#include "omcid.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "omcid_selfdesc.h"
#include "base/base.h"
#include <string.h>
#include <unistd.h>

#define SD_CLASS  287u
#define MED_CLASS 288u
#define ATT_CLASS 289u

static const struct omcid_sd_class *sd_rec(u16 cid)
{
	u32 lo = 0, hi = omcid_sd_nclasses;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		if (omcid_sd_classes[mid].class_id == cid)
			return &omcid_sd_classes[mid];
		if (omcid_sd_classes[mid].class_id < cid)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}


/* ======================================================================================================== 287 == */
static enum omci_result sd_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				u32 *size)
{
	(void)ctx; (void)me;
	if (attr == 1)
		*size = omcid_selfdesc_me_type_table(mib, buf, cap);
	else if (attr == 2)
		*size = omcid_selfdesc_msg_type_table(buf, cap);
	else
		return OMCI_MR_PROC_ERR;
	return OMCI_MR_OK;
}

static const struct omci_tbl_class sd_tbl = { .tbl_mask = 0xC000u, .copy = sd_copy, .update = NULL, .ops = NULL };

static const struct me_attr sd_attrs[] = {
	{ 1, 2, 0, 1, 0, "ME type table" },
	{ 2, 1, 2, 1, 0, "Message type table" },
};

static const struct me_class me_omci = {
	.class_id = SD_CLASS, .name = "OMCI",
	.attrs = sd_attrs, .nattr = (u8)ARRAY_LEN(sd_attrs), .data_size = 3,
	.tbl = &sd_tbl,
	.actions = { [OMCI_ACT_GET] = omci_tbl_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next },
};

/* ======================================================================================================== 288 == */
/*@ the number of the class's attributes stock2 lists: descriptors with a non-zero prop word counted from attribute 1,
 * stopping at the first empty one (@0x41b9d0-0x41b9e4) — the model holds exactly the described ones */
static u32 attr_count(const struct omcid_model_class *mc)
{
	u32 n = 0;
	while (n < 16u && omcid_model_attr(mc, (u8)(n + 1)))
		n++;
	return n;
}

/*@ the 289 instance ids of a class's attributes into buf: (index << 12) | class id, index 0-based (@0x41ba10-0x41ba2c) */
static u32 attr_ids(const struct omcid_model_class *mc, u16 cid, u8 *buf, u32 cap, u32 at)
{
	u32 n = attr_count(mc);
	for (u32 i = 0; i < n && at + 2 <= cap; i++, at += 2)
		set_be16(buf + at, (u16)(i << 12 | (cid & 0xfffu)));
	return at;
}

/*@ tbl_copy @0x41b950. The instance (a class id) is the described class; 287 / 288 / 289 themselves have no record lookup
 * here (`addiu v0,a1,-287; sltiu v0,2` / `& 4095 == 289` @0x41b96a-0x41b97c -> record NULL: their attribute, alarm and
 * AVC tables are empty).
 *   attr 2 Attributes table: the class's 289 instance ids. ⛔ OMCID-FIX(selfdesc attr table one): stock2's count loop
 *     exits with N - 1 and returns an empty table when that is 0 (`beqz v0` @0x41b9e6), so a class with exactly ONE
 *     attribute (ONU data 2, GAL Ethernet profile 272, …) reports none; ours lists it.
 *   attr 4 Alarms table: the record's alarm numbers (+0x64c / +0x650, @0x41ba52-0x41ba98).
 *   attr 5 AVCs table: the numbers of the attributes whose prop has bit 0x8 (AVC), 1..16 (@0x41bab0-0x41bb16).
 *   attr 7 Instances table: 287 -> {0} (@0x41bb38-0x41bb62); 288 -> the ME type table (the class ids — 287's attribute
 *     1, with its OMCID-FIX(me type table dup), @0x41bb66-0x41bb92); 289 -> the attribute ids of every class that has
 *     an ME in the MIB (@0x41bb96-0x41bc26) — ⛔ OMCID-FIX(selfdesc 289 instances): stock2 emits a class's ids once PER
 *     ME (8 priority queues = 8 copies); ours once per class; any other class -> its MEs' instance ids in MIB order
 *     (@0x41bc2a-0x41bca8).
 *   any other attribute -> -7. */
static enum omci_result med_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				 u32 *size)
{
	u16 cid = me->instance;
	bool norec = (u16)(cid - 287u) < 2u || (cid & 0xfffu) == ATT_CLASS;
	const struct omcid_model_class *mc = omcid_model_find(cid);
	const struct omcid_sd_class *sc = sd_rec(cid);
	u32 n = 0;
	(void)ctx;
	*size = 0;
	switch (attr) {
	case 2:
		if (!norec && mc)
			n = attr_ids(mc, cid, buf, cap, 0);
		break;
	case 4:
		if (!norec && sc)
			for (u32 i = 0; i < sc->nalarm && n < cap; i++)
				buf[n++] = sc->alarms[i];
		break;
	case 5:
		if (!norec && mc)
			for (u8 a = 1; a <= 16 && n < cap; a++) {
				const struct omcid_model_attr *ma = omcid_model_attr(mc, a);
				if (ma && (ma->prop & OMCID_AP_AVC))
					buf[n++] = a;
			}
		break;
	case 7:
		if (cid == SD_CLASS) {
			if (cap >= 2) {
				set_be16(buf, 0);
				n = 2;
			}
		} else if (cid == MED_CLASS) {
			n = omcid_selfdesc_me_type_table(mib, buf, cap);
		} else if ((cid & 0xfffu) == ATT_CLASS) {
			for (u32 k = 0; k < omcid_stock2_class_order_n; k++) {
				u16 c = omcid_stock2_class_order[k];
				bool dup = false;
				for (u32 j = 0; j < k; j++)
					dup = dup || omcid_stock2_class_order[j] == c;
				if (!dup && mib_me_next(mib, c, NULL))
					n = attr_ids(omcid_model_find(c), c, buf, cap, n);
			}
		} else {
			for (struct me *p = mib_me_next(mib, cid, NULL); p && n + 2 <= cap; p = mib_me_next(mib, cid, p), n += 2)
				set_be16(buf + n, p->instance);
		}
		break;
	default:
		return OMCI_MR_PARAM_ERR;
	}
	*size = n;
	return OMCI_MR_OK;
}

static const struct omci_tbl_class med_tbl = { .tbl_mask = 0x5A00u, .copy = med_copy, .update = NULL, .ops = NULL };

static const struct me_attr med_attrs[] = {
	{ 1, 25, 0,  1, 0, "Name" },
	{ 2, 2,  25, 1, 0, "Attributes table" },
	{ 3, 1,  27, 1, 0, "Access" },
	{ 4, 1,  28, 1, 0, "Alarms table" },
	{ 5, 1,  29, 1, 0, "AVCs table" },
	{ 6, 4,  30, 1, 0, "Actions" },
	{ 7, 2,  34, 1, 0, "Instances table" },
	{ 8, 1,  36, 1, 0, "Support" },
};

/*@ Get: the four get handlers fill a copy, then the generic Get (a table attribute in the mask -> its copy). None can fail
 * for a served instance (the class is known): name_get @0x41be54 = 25 bytes of the record name (+0x62c; the model's
 * class name, NUL-padded), access_get @0x41bde4 = record +0x648, actions_get @0x41bd54 = a 32-bit map, bit v set when
 * the record's action slot v (+0x588 + 4v, v < 30) is non-NULL (the model's stock_actions), support_get @0x41bce4 =
 * record +0x654. */
static enum omci_result med_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp = *me;
	const struct omcid_model_class *mc = omcid_model_find(me->instance);
	const struct omcid_sd_class *sc = sd_rec(me->instance);
	memset(tmp.data, 0, 37);
	if (mc && mc->name)
		memcpy(tmp.data, mc->name, strnlen(mc->name, 25));
	if (sc) {
		tmp.data[27] = sc->access;
		tmp.data[36] = sc->support;
	}
	if (mc) {
		u32 a = mc->stock_actions & 0x3fffffffu;
		tmp.data[30] = (u8)(a >> 24); tmp.data[31] = (u8)(a >> 16);
		tmp.data[32] = (u8)(a >> 8);  tmp.data[33] = (u8)a;
	}
	return omci_tbl_get(ctx, mib, &tmp, req, rsp);
}

static const struct me_class me_med = {
	.class_id = MED_CLASS, .name = "Managed Entity",
	.attrs = med_attrs, .nattr = (u8)ARRAY_LEN(med_attrs), .data_size = 37,
	.tbl = &med_tbl,
	.actions = { [OMCI_ACT_GET] = med_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next },
};

/* ======================================================================================================== 289 == */
/*@ tbl_copy @0x410e70: attribute 8 only (else -7); the described attribute (class = instance & 0xfff, number = (instance
 * >> 12) + 1) must be an ENUM with a code-point list (descriptor +52 / +56; else -7, @0x410eb8-0x410ec4) -> its code
 * points, BE16 each (@0x410f04-0x410f2c) */
static enum omci_result att_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				 u32 *size)
{
	u16 cid = (u16)(me->instance & 0xfffu);
	u8 n = (u8)((me->instance >> 12) + 1u);
	const struct omcid_model_attr *ma = omcid_model_attr(omcid_model_find(cid), n);
	const struct omcid_sd_class *sc = sd_rec(cid);
	(void)ctx; (void)mib;
	*size = 0;
	if (attr != 8 || !ma || ma->fmt != OMCID_FMT_ENUM || !sc)
		return OMCI_MR_PARAM_ERR;
	for (u8 i = 0; i < sc->ncp; i++)
		if (sc->cp[i].attr == n) {
			for (u8 k = 0; k < sc->cp[i].n && *size + 2 <= cap; k++, *size += 2)
				set_be16(buf + *size, sc->cp[i].v[k]);
			return OMCI_MR_OK;
		}
	return OMCI_MR_PARAM_ERR;
}

static const struct omci_tbl_class att_tbl = { .tbl_mask = 0x0100u, .copy = att_copy, .update = NULL, .ops = NULL };

static const struct me_attr att_attrs[] = {
	{ 1, 25, 0,  1, 0, "Name" },
	{ 2, 2,  25, 1, 0, "Size" },
	{ 3, 1,  27, 1, 0, "Access" },
	{ 4, 1,  28, 1, 0, "Format" },
	{ 5, 4,  29, 1, 0, "Lower limit" },
	{ 6, 4,  33, 1, 0, "Upper limit" },
	{ 7, 4,  37, 1, 0, "Bit field" },
	{ 8, 2,  41, 1, 0, "Code points table" },
	{ 9, 1,  43, 1, 0, "Support" },
};

/*@ Get. A table attribute in the mask -> the table Get (attribute 8 through att_copy). Otherwise the Get core
 * get_handle_helper 0x429aec reads the WHOLE ME once per requested attribute (me_data_read 0x40ab28 -> the fetch
 * 0x40a9d4, which returns the first getter error, @0x40aab2-0x40aace) and every one of 289's eight getters runs (its
 * attributes' prop words are 0x1: none is outside the fetch mask). DATA: lower_limit_get @0x41116c and upper_limit_get
 * @0x4110a4 return -7 unless the described attribute's format is 1 / 3 / 4 (`li a2,13; and` @0x4111d6), bit_field_get
 * @0x410fe8 unless it is 2 (`cmpi a1,2` @0x41104a) — so for EVERY attribute one getter fails and so does every read:
 * stock2 answers every non-table Get of 289 with result 9 (attribute mask 0, the requested attributes that fit the value
 * budget in the execution mask — @0x429b6a-0x429b74, @0x429bc4-0x429bce). Copied: the values the five getters that
 * succeed compute — name_get @0x4113a0 (D+60, 25 B), size_get @0x411448 (D+12, 0 for a table), access_get @0x4112d0
 * (prop & 7), format_get @0x411234 (D+28), support_get @0x410f4c (D+88) — never reach the OLT (the same read fails).
 * Layout: the table Get's (omcid_table.c): baseline result, mask, 25 value bytes, optional mask, execution mask. */
static enum omci_result att_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	static const u8 zero[OMCI_BASELINE_GET_VALUES_MAX];
	u16 mask, exec = 0;
	u32 used = 0;
	if (req->content_len < 2)
		return omci_tbl_get(ctx, mib, me, req, rsp);
	mask = (u16)((u16)req->content[0] << 8 | req->content[1]);
	if (mask & 0x0100u)
		return omci_tbl_get(ctx, mib, me, req, rsp);   /* attribute 8, the code points */
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at = omci_tbl_attr(me->cls, n);
		if (!(mask & omci_attr_bit(n)))
			continue;
		if (!at) {
			exec |= omci_attr_bit(n);
			continue;
		}
		if (!req->extended && used + at->size > OMCI_BASELINE_GET_VALUES_MAX)
			break;   /*@ `sltu a0,v1; btnez` @0x429b50: the rest is not read */
		used += at->size;
		exec |= omci_attr_bit(n);
	}
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_ATTR_FAILED);
	omci_rsp_put_be16(rsp, 0);
	if (req->extended) {
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, exec);
	} else {
		omci_rsp_put_bytes(rsp, zero, sizeof zero);
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, exec);
	}
	return OMCI_MR_ATTR_FAILED;
}

static const struct me_class me_att = {
	.class_id = ATT_CLASS, .name = "Attribute",
	.attrs = att_attrs, .nattr = (u8)ARRAY_LEN(att_attrs), .data_size = 44,
	.tbl = &att_tbl,
	.actions = { [OMCI_ACT_GET] = att_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next },
};

/* ===================================================================================== the transient instance == */
/*@ the dispatcher's transient instance (stock2 msg_handle 0x4096de / 0x409708 / 0x409738; the class table there is
 * stock2's records = the model's classes). OMCID-FIX(selfdesc instance assert): stock2 aborts on a 287 / 288 instance
 * it does not serve (the NULL-class assert above) — ours answers it like any unknown instance (5), as stock2 itself does
 * for 289.
 * The transient is THIS file's classes' instance rule: it is made only while the class in force at the number carries this
 * file's table hooks — omcid's class, or one a model derives from it (its handlers kept). A model's OWN class at the number
 * (`replaces`: the G-010G-R's HwVoipImageOld at 289 in its CIG mode, libmib's Huawei-type table) holds the instances it
 * makes and no other: an instance id the self-description rule would serve is one the stock ONT lacks (its own answer). */
bool omcid_selfdesc_transient(const struct me_class *cls, u16 class_id, u16 instance, struct me *out)
{
	const struct omci_tbl_class *own = class_id == SD_CLASS ? &sd_tbl : class_id == MED_CLASS ? &med_tbl : &att_tbl;
	if (!cls || cls->tbl != own)   /* olt-mutant:selfdesc_model_class */
		return false;
	if (class_id == SD_CLASS) {
		if (instance != 0)
			return false;
	} else if (class_id == MED_CLASS) {
		if (!omcid_model_find(instance))
			return false;
	} else if (class_id == ATT_CLASS) {
		if (!omcid_model_attr(omcid_model_find((u16)(instance & 0xfffu)), (u8)((instance >> 12) + 1u)))
			return false;
	} else {
		return false;
	}
	memset(out, 0, sizeof *out);
	out->class_id = class_id;
	out->instance = instance;
	out->cls = cls;
	return true;
}

static const struct me_class *const sd_classes[] = { &me_omci, &me_med, &me_att };
static const struct omcid_group sd_group = { "selfdesc", sd_classes, (u32)ARRAY_LEN(sd_classes), NULL, 0, NULL };
OMCID_GROUP(sd_group);
