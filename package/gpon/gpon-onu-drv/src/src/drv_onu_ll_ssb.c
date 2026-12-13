/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_octrll.h"
#include "drv_onu_resource_gpe.h"	/* ONU_GPE_LLT_NIL */
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_iqm.h"
#include <linux/unaligned.h>	/*@ #FAITHFUL-999zzzzo0: hdr[0] and the tag are UNALIGNED
				   in the oracle (lwl/lwr @0x5e89c/0x5e8a0, swl/swr
				   @0x5e930/0x5e938) — never a plain u32 access. */

extern onu_lock_t ictrlc_lock;
extern onu_lock_t octrlc_lock;
extern onu_lock_t link_lock;

#define ONU_RAM_PACKET_BUFFER_OFFSET \
				(sbs0ctrl_r32(bar1) & SBS0CTRL_BAR1_BA1V_MASK)

#define MAX_LENGTH_CHECK 256

static const uint32_t link_port[3] = { 	0,
					ONU_LINK0_SIZE/4,
					(2*ONU_LINK0_SIZE)/4
};

static const uint32_t ictrlc_port[2] = {0, ONU_ICTRLC0_SIZE/4};

/* Fields of "Enqueue Request 0 Parameter Register 1" */
/** Tail LSA
    The logical SSB address of the second PDU segment */
#define NLSA_MASK 0x7FFF0000
/** field offset */
#define NLSA_OFFSET 16
/** PDU Type
    The PDU type is provided by SDMAx as a basic HW classification */
#define PDUT_MASK 0x00007000
/** field offset */
#define PDUT_OFFSET 12

/* Fields of "Enqueue Request 0 Parameter Register 2" */
/** GEM Port Index
    The GEM Port Index is mapped from the GEM Port Identifier in ICTRLG */
#define GPIX_MASK 0x00FF0000
/** field offset */
#define GPIX_OFFSET 16
/** PDU Length
    The PDU Length in Bytes */
#define PLEN_MASK 0x0000FFFF
/** field offset */
#define PLEN_OFFSET 0

/* Fields of "Enqueue Request 0 Parameter Register 3" */
/** Tail LSA
    The logical SSB address of the stored PDU tail */
#define TLSA_MASK 0x7FFF0000
/** field offset */
#define TLSA_OFFSET 16
/** Head LSA
    The logical SSB address of the stored PDU head */
#define HLSA_MASK 0x00007FFF
/** field offset */
#define HLSA_OFFSET 0

/* Fields of Deliver Request Parameter */
/** QOSL
    The logical SSB address of the stored PDU tail */
#define QOSL_MASK 0x7FFF0000
/** field offset */
#define QOSL_OFFSET 16
/** IPN
    Ingress Port Number */
#define IPN_MASK 0x00000F00
/** field offset */
#define IPN_OFFSET 8
/** COL
    Color code */
#define COL_MASK 0x03000000
/** field offset */
#define COL_OFFSET 24
/** CMD
    Command code to the TMU */
#define CMD_MASK 0x0C000000
/** field offset */
#define CMD_OFFSET 26
/** QID
    Defines the target egress queue */
#define QID_MASK 0x00FF0000
/** field offset */
#define QID_OFFSET 16

/* Fields of Schedule Request 0 Parameter Register 1*/
/** Egress Port Number
*/
#define SRQST_EPN_MASK 0x0000007F
/** field offset */
#define SRQST_EPN_OFFSET 0
/** Command Code
    Identifies the command to be performed.
	0x0 ER Enqueue Request (do nor use)
	0x1 SR Schedule Request (use this)
	0x2 BR Backlog Request (do not use)
	0x3 NOP reserved (do not use)
*/
/* Fields of Schedule Request 0 Parameter Register 2*/
#define SRQST_CMD_MASK 0x000C0000
/** field offset */
#define SRQST_CMD_OFFSET 18
/** Source Identifier
    Identifies the OCTRLC as the source of the command.
	53 OCTRLC send the request command from the OCTRLC
*/
#define SRQST_SRC_MASK 0x03F00000
/** field offset */
#define SRQST_SRC_OFFSET 20
/** Destination Identifier
    Identifies the TMU as the destination.
	57 TMU send the request command to the TMU
*/
#define SRQST_DST_MASK 0xFC000000
/** field offset */
#define SRQST_DST_OFFSET 26

/* Fields of Schedule Respond 0 Parameter Register 1*/
/** Segment Count
    Given in number of SSB segments.
*/
#define SRSND_SEGL_MASK 0x000003FF
/** field offset */
#define SRSND_SEGL_OFFSET 0
/** PDU Type
    Defines the type of data packet:
	0x0 ETH Ethernet
	0x1 IP Internet Protocol
	0x2 MPLS MPLS
	0x3 OMCI OMCI
	0x4 RES4 Reserved
	0x5 RES5 Reserved
	0x6 RES6 Reserved
	0x7 CMD Command
*/
#define SRSND_PDUT_MASK 0x0000E000
/** field offset */
#define SRSND_PDUT_OFFSET 13

/* Fields of Schedule Respond 0 Parameter Register 2*/
/** Header Length
    Given in number of bytes.
*/
#define SRSND_HDRL_MASK 0x000000FF
/** field offset */
#define SRSND_HDRL_OFFSET 0
/** Offset Value
    Given in number of bytes.
*/
#define SRSND_OFFS_MASK 0x0000FF00
/** field offset */
#define SRSND_OFFS_OFFSET 8

/* Fields of Schedule Respond 0 Parameter Register 3*/
/** Head Logical Segment Address
    LSA of the first segment that is used to hold the packet data.
*/
#define SRSND_HLSA_MASK 0x00007FFF
/** field offset */
#define SRSND_HLSA_OFFSET 0
/** Tail Logical Segment Address
    LSA of the last segment that is used to hold the packet data.
*/
#define SRSND_TLSA_MASK 0x7FFF0000
/** field offset */
#define SRSND_TLSA_OFFSET 16
/* Fields of Schedule Respond 0 Parameter Register 4*/
/** Body Length
    Given in number of bytes.
*/
#define SRSND_BDYL_MASK 0x0000FFFF
/** field offset */
#define SRSND_BDYL_OFFSET 0

#define REQ_C		(1 << 29)
#define RVAL(val, name) (((val) << name##_OFFSET) & name##_MASK)

STATIC int ssb_octrlc_write(const uint32_t *data);

void ssb_init(void)
{
	link_w32_table(LINK_CTRL_RSR, ctrl, link_port[0]);
	link_w32_table(LINK_CTRL_RSR, ctrl, link_port[1]);
	link_w32_table(LINK_IRNEN_RXR, irnen, link_port[0]);
	link_w32_table(LINK_IRNEN_RXR, irnen, link_port[1]);
	octrlc_w32(OCTRLC_CTRL_RSR | OCTRLC_CTRL_RSX | OCTRLC_CTRL_BMX, ctrl);
}

int ssb_egress_info_read(const uint8_t epn, struct onu_pdu_info *info)
{
	int ret = 0;
	uint8_t cmd = 1, src = 53, dst = 57;
	uint32_t tmp[4] = {0}, cnt = 0, reg;
	unsigned long flags = 0;

	/* reset info values */
	info->len = 0;
	info->segments = 0;
	info->seg_offset = 0;
	info->hlsa = ONU_GPE_LLT_NIL;
	info->tlsa = ONU_GPE_LLT_NIL;

	tmp[0] |= RVAL(epn, SRQST_EPN);
	tmp[1] |= RVAL(cmd, SRQST_CMD);
	tmp[1] |= RVAL(src, SRQST_SRC);
	tmp[1] |= RVAL(dst, SRQST_DST);

	onu_spin_lock_get(&octrlc_lock, ONU_LOCK_MODE_NONE, &flags);

	/* send SCHEDULE_REQUEST */
	ret = ssb_octrlc_write(tmp);
	if (ret != 0)
		goto SSB_EGRESS_INFO_READ_ERROR;

	/* wait SCHEDULE_RESPOND */
	reg = octrlc_r32(len);
	while (((reg & OCTRLC_LEN_PACR_MASK) == 0) && (cnt++ < 3000))
		reg = octrlc_r32(len);
	if (cnt >= 3000) {
		ret = -2;
		goto SSB_EGRESS_INFO_READ_ERROR;
	}
	/* check for SOP */
	if ((octrlc_r32(irnicr) & OCTRLC_IRNEN_SOP) == 0) {
		ONU_DEBUG_ERR("no SOP in equeue");
		ret = -3;
		goto SSB_EGRESS_INFO_READ_ERROR;
	}

	/* read SCHEDULE_RESPOND */
	cnt = 0;
	tmp[cnt++] = octrlc_r32(data0);
	tmp[cnt++] = octrlc_r32(data1);
	/* check for EOP */
	if ((octrlc_r32(irnicr) & OCTRLC_IRNEN_EOP) == 0) {
		ONU_DEBUG_ERR("no EOP in equeue");
		ret = -3;
		goto SSB_EGRESS_INFO_READ_ERROR;
	}
	tmp[cnt++] = octrlc_r32(data0);
	tmp[cnt++] = octrlc_r32(data1);

	onu_spin_lock_release(&octrlc_lock, ONU_LOCK_MODE_NONE, flags);

	/* fill pdu info*/
	info->pdu_type	 = (enum gpe_pdu_type)
			   ((tmp[0] & SRSND_PDUT_MASK) >> SRSND_PDUT_OFFSET);
	info->segments	 =  (tmp[0] & SRSND_SEGL_MASK) >> SRSND_SEGL_OFFSET;
	info->hdr_len	 =  (tmp[1] & SRSND_HDRL_MASK) >> SRSND_HDRL_OFFSET;
	info->bdy_offset =  (tmp[1] & SRSND_OFFS_MASK) >> SRSND_OFFS_OFFSET;
	info->hlsa 	 =  (tmp[2] & SRSND_HLSA_MASK) >> SRSND_HLSA_OFFSET;
	info->tlsa	 =  (tmp[2] & SRSND_TLSA_MASK) >> SRSND_TLSA_OFFSET;
	info->bdy_len	 =  (tmp[3] & SRSND_BDYL_MASK) >> SRSND_BDYL_OFFSET;
	info->len	 =  info->hdr_len + info->bdy_len;
	info->seg_offset =  info->hdr_len ? SBB_SEG_GET(info->hdr_len) : 1;

	if (info->bdy_len && info->segments == 0) {
		info->segments = info->seg_offset +
				 SBB_SEG_GET(info->bdy_len + info->bdy_offset);
	}

	return ret;

SSB_EGRESS_INFO_READ_ERROR:
	onu_spin_lock_release(&octrlc_lock, ONU_LOCK_MODE_NONE, flags);
	return ret;
}

STATIC int link_length_read(const uint8_t idx)
{
	uint32_t reg;
	reg = link_r32_table(len, link_port[idx]);
	return (reg & LINK_LEN_LENR_MASK) >> LINK_LEN_LENR_OFFSET;
}

STATIC void link_data_read(const uint8_t idx, uint32_t *data)
{
	data[0] = link_r32_table(data0, link_port[idx]);
	data[1] = link_r32_table(data1, link_port[idx]);
}

STATIC int link_sop(const uint8_t idx)
{
	return link_r32_table(ctrl, link_port[idx]) & LINK_CTRL_SOP;
}

STATIC int link_eop(const uint8_t idx)
{
	return link_r32_table(ctrl, link_port[idx]) & LINK_CTRL_EOP;
}

void link_data_request(const uint8_t idx)
{
	uint32_t reg;

	if (link_length_read(idx))
		return;

	reg = link_r32_table(ctrl, link_port[idx]);
	link_w32_table(reg | LINK_CTRL_REQ, ctrl, link_port[idx]);
}

int link_fifo_read(const uint8_t idx, uint32_t *pos, const uint32_t max_size, uint32_t *data)
{
	/*@ #FAITHFUL-PORT (#230): LINK_FIFO_READ_HAS_NO_POSITION_CHECK.
	   🔴 WE USED TO CLASSIFY THE EOP POSITION AND RETURN -2 / -3. The oracle does not, and its
	   whole 296-byte body contains EXACTLY ONE negative immediate — `addiu $fp,$zero,-0x1`
	   @0x5f574. The return is built entirely from the EOP flag:
	       5f524  andi $2,$2,0x1        ; eop
	       5f528  xori $fp,$2,0x1       ; !eop
	       5f540  negu $fp,$fp          ; 0 if eop, -1 if not
	   so link_fifo_read returns ONLY 0 (EOP seen) or -1 (empty, or ran to length with no EOP).
	   The `off = a2x ? 18 : 14` window and the "extended baseline not supported yet" arm are
	   4.5.0 scaffolding — same family as the `ignore_error` finding.

	   ⚠⚠ THIS WAS NOT COSMETIC: IT DROPPED OMCI FRAMES. Our only caller,
	   onu_gpe_omci_handle, runs omci_read() ONLY on ret == 0, so any OMCI frame whose EOP did
	   not land at exactly `off` was discarded and 32 ERR lines were printed instead. The oracle
	   @0x2a0fc is a bare `bnez $2, 0x2a30c` — process on 0, otherwise fall straight through to
	   link_data_request, with no third arm anywhere in the function. OMCI is the management
	   channel, so this rejected exactly the extended-baseline messages the dead comment above
	   the check was anticipating.

	   ⭐ HOW IT WAS FOUND, worth keeping: the ko_audit row here is `OURS-EXTRA-CALLEE
	   link_fifo_read: we call ['onu_debug_print']; the oracle never does`. CLAUDE.md classes
	   the ~97 debug-print rows as functionally inert and warns only about the MISSING
	   direction hiding a dropped branch. This is the OURS-EXTRA MIRROR — our two extra prints
	   were the visible edge of two extra ERROR RETURNS. An extra print is not automatically
	   cosmetic either; check what its arm RETURNS. */
	/*@ #FAITHFUL-999zzzzs8 (COP_MESSAGE_LINK_FIFO_SPEC section 3, re-read from the .ko 2026-09-15):
	   THE ORACLE NEVER WRAPS `*pos'. Its only two writers are the SOP reset (`sw $zero,0($16)'
	   @0x5f510, taken iff ctrl bit 1 is set) and the unconditional `+= 2' in the exit test's
	   delay slot (@0x5f554-@0x5f560). A word whose position is >= max is still READ from the
	   FIFO -- into an 8-byte stack scratch (`addiu $5,$sp,0x10' @0x5f548, selected by
	   `sltu $3,$3,$22' @0x5f530) -- so the caller's buffer keeps the frame's FIRST `max' words
	   and `*pos' reports the frame's TRUE length. We used to reset `*pos' to 0 when it reached
	   max, which overwrote the START of the caller's buffer with the tail of an over-long frame
	   and reported a wrapped length. cop_message_receive depends on the true length: its
	   `len >= 11' arm is the over-capacity CLAMP (@0x4f154), unreachable behind a wrapping
	   reader. Loop shape as the oracle's (@0x5f4fc..@0x5f568): SOP test, p = *pos, EOP test,
	   read, *pos += 2, exit on i == len (returning the last word's EOP verdict) or on EOP. */
	uint32_t i, len, p, scratch[2];
	int ret = -1;				/*@ oracle @0x5f574: len == 0 -> -1, *pos untouched */

	len = link_length_read(idx);
	if (len == 0)
		return ret;

	for (i = 0; i < len; i++) {
		if (link_sop(idx))			/*@ @0x5f4fc/@0x5f504: ctrl bit 1 */
			*pos = 0;			/*@ @0x5f510 */
		p = *pos;				/*@ @0x5f520, AFTER the SOP reset */
		ret = -(link_eop(idx) ^ 1);		/*@ @0x5f518-@0x5f540: andi 1, xori 1, negu = -(eop ^ 1) */
		link_data_read(idx, p < max_size ? &data[p] : scratch);	/*@ @0x5f54c, never skipped */
		*pos += 2;				/*@ @0x5f554-@0x5f560, unconditional */
		if (ret == 0)				/*@ @0x5f564 bnez $fp */
			break;
	}

	return ret;
}

void link_info_read(const uint32_t *data, struct onu_pdu_info *info)
{
	memset(info, 0x00, sizeof(struct onu_pdu_info));
	info->len = (data[3] & IQM_DRP2_PLEN_MASK) >> IQM_DRP2_PLEN_OFFSET;
	info->segments = SBB_SEG_GET(info->len);
	info->hlsa = (data[2] & IQM_DRP3_HLSA_MASK) >> IQM_DRP3_HLSA_OFFSET;
	info->tlsa = (data[2] & IQM_DRP3_TLSA_MASK) >> IQM_DRP3_TLSA_OFFSET;
}

int ssb_ingress_data_read(const struct onu_pdu_info *info, uint8_t *data)
{
	int ret = 0;
	uint32_t lsa, len = info->len, to_copy;
	uint8_t *ptr;
	unsigned long psa;

	if (data == NULL || info->segments == 0 || info->tlsa == ONU_GPE_LLT_NIL
	    || info->hlsa == ONU_GPE_LLT_NIL || info->len == 0) {
		ret = -1;
		goto err;
	}

	ptr = data;
	lsa = info->hlsa;
	do {
		if (len > ONU_GPE_BUFFER_SEGMENT_SIZE)
			to_copy = ONU_GPE_BUFFER_SEGMENT_SIZE;
		else
			to_copy = len;

		psa =
		    ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
		    (lsa * ONU_GPE_BUFFER_SEGMENT_SIZE);

		/*@ #FAITHFUL-999zzzzv8 (W379 item 3): memcpy EXACTLY to_copy bytes, as 7.5.1 does -- `jal memcpy' @0x5f744 with
		   a2 = 0x40 in the delay slot (full segment) and @0x5f6d8 with a2 = the remaining length (last
		   segment), from the same 0xBF200000 + BAR1 window. The 4.5.0 word loop stored whole words, so
		   for len % 4 != 0 it wrote 1..3 bytes PAST len into the caller's buffer. */
		memcpy(ptr, (const void *)psa, to_copy);
		ptr += to_copy;

		len -= to_copy;
		if (len)
			lsa = fsqm_llt_read(lsa);
	} while (len);

	if (lsa != info->tlsa)
		ONU_DEBUG_ERR("tlsa & lsa not equal");

err:
	fsqm_segment_free(info->tlsa, info->hlsa, info->segments, info->seg_offset);

	return ret;
}

STATIC int ssb_data_read(const uint32_t max_len, uint8_t *data,
			 const uint32_t hlsa, const uint32_t byte_offset,
			 const uint32_t seg_offset)
{
	uint32_t lsa, len = max_len, to_copy, i;
	uint8_t *ptr;
	unsigned long psa;

	ptr = data;
	lsa = hlsa;

	/* skip offset segments*/
	for (i = 0; i < seg_offset; i++)
		lsa = fsqm_llt_read(lsa);

	to_copy = (len > ONU_GPE_BUFFER_SEGMENT_SIZE) ||
		  (ONU_GPE_BUFFER_SEGMENT_SIZE - byte_offset) < len ?
			ONU_GPE_BUFFER_SEGMENT_SIZE - byte_offset : len;
	psa = ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
	      (lsa * ONU_GPE_BUFFER_SEGMENT_SIZE) + byte_offset;

	while (len) {
		/*@ #FAITHFUL-PORT(999zzzzy3), W411-04: one memcpy per segment, as the oracle's reader
		   (anon@0x5e9ac, `jal memcpy' @0x5ea70 with a2 = the chunk). Until r551 this was 4.5.0's
		   per-word register read + per-byte extract (or one uncached byte load per byte). */
		memcpy(ptr, (const void *)psa, to_copy);
		ptr += to_copy;

		len -= to_copy;

		to_copy = len > ONU_GPE_BUFFER_SEGMENT_SIZE ?
				ONU_GPE_BUFFER_SEGMENT_SIZE : len;
		if (len)
			lsa = fsqm_llt_read(lsa);

		psa = ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
		      (lsa * ONU_GPE_BUFFER_SEGMENT_SIZE);
	}

	return 0;
}

int ssb_egress_data_read(const struct onu_pdu_info *info, uint8_t *data)
{
	int ret = 0;

	if(info->tlsa == ONU_GPE_LLT_NIL || info->hlsa == ONU_GPE_LLT_NIL)
		return -1;

	if (data == NULL || info->segments == 0 ||
	    info->len == 0 || info->pdu_type != GPE_PDU_TYPE_ETH ||
	    info->hdr_len + info->bdy_offset + info->bdy_len >
	    info->segments * ONU_GPE_BUFFER_SEGMENT_SIZE ||
	    info->bdy_offset > ONU_GPE_BUFFER_SEGMENT_SIZE ||
	    info->seg_offset > info->segments) {
		ret = -1;
		goto err;
	}

	/* read Ethernet packet header*/
	ssb_data_read(info->hdr_len, data, info->hlsa, 0, 0);

	/* read Ethernet packet body*/
	ssb_data_read(info->bdy_len, &data[info->hdr_len], info->hlsa,
		      info->bdy_offset, info->seg_offset);

err:
	fsqm_segment_free(info->tlsa, info->hlsa, info->segments, info->seg_offset);

	return ret;
}

/*@ #FAITHFUL-999zzzzo0 (#365): ssb_seg_write_hdr_tag — the ORACLE's one-segment writer,
   anon@0x5e844, 360 B (bounded by its own prologue @0x5e84c and its single jr $ra
   @0x5e9a4; the nearest FUNC symbols are sce_istat_get @0x5e71c/176 B and ssb_init
   @0x5f0c0, a 2292-byte symbol gap, so --disassemble-symbols= cannot bound it).
   Callers: ssb_data_write 2x (@0x5fb10 with hdr/tag, @0x5fb30 with 0/0 — the loop's
   back-edge j 0x5fb20 re-enters ONLY the second, so ONLY THE FIRST SEGMENT can carry a
   header or a tag) and ssb_cmd_write 1x (@0x600d0, a3=0 ARG5=0).

   WHAT OURS DID: three arguments, no header, no tag, clamped by the CALLER to
   min(len,64), and it returned 0/-1 rather than the number of SOURCE bytes consumed.
   The oracle passes the FULL remaining length and clamps HERE, and its return is what
   ssb_data_write subtracts from the remaining length (0x5fb3c subu $16,$16,$20) and
   what ssb_cmd_write compares against its own len (0x600d8 bne $2,$17).

   BYTE ORDER, all four (hdr,tag) combinations, from the disassembly:
     [hdr payload hdr[0] B] [src 0..11] [tag, 4 B BE] [rest of src, clipped to space]
     · hdr[0] read UNALIGNED @0x5e89c/0x5e8a0; skipped entirely when 0 (@0x5e8a4) —
       dst is NOT advanced, so a {0,...} header is a no-op.
     · memcpy(dst, hdr+4, hdr[0]) @0x5e8b0 (a1 = hdr+4 @0x5e8b4, delay slot).
     · space = 64 - hdr[0] @0x5e8c8, and it is SIGNED from here on.
     · the tag is inserted only when tag != 0 (@0x5e8d0) AND space >= 16
       (slti @0x5e8d8, SIGNED) AND len >= 12 (sltiu @0x5e8e0) — three tests, in that
       order; the 12 bytes are three unaligned lwl/lwr + swl/swr pairs
       (0x5e8fc-0x5e92c) and the tag is a swl/swr pair at dst+12 (0x5e930/0x5e938),
       i.e. big-endian bytes 81 00 XX XX at frame offsets 12..15 — an 802.1Q TPID+TCI
       immediately after DA(6)+SA(6). The RX mirror in mod_onu_netdev
       (netdev_util_remove_vlan_tag, PUNT_RX_DELIVERY_SPEC.md) tests p[12]==0x81 &&
       p[13]==0x00 and pulls 4 — the same contract from the other direction.
     · tail: len -= consumed; if (len > space) len = space (slt/movn @0x5e950/0x5e954,
       SIGNED); blez -> return consumed (@0x5e958); else memcpy and return
       consumed + len (@0x5e964/0x5e970).
   ⚠ THE COMPARISONS MUST STAY SIGNED. With hdr[0] > 64 `space` goes negative, the
     helper returns 0, and ssb_data_write then allocates a segment per iteration until
     the FSQM pool is exhausted and it fails with -1. An unsigned port would instead
     memcpy a ~4 GB length. That is oracle behaviour; reproduce it.
   ⚠ memcpy, not the old reg_w32 word loop: the oracle copies with memcpy at BOTH sites
     (0x5e8b0, 0x5e964) and the SSB is plain SoC RAM at KSEG1|0x1F200000 (our
     ONU_SBS0RAM_BASE) with a dynamic BAR1 offset (our ONU_RAM_PACKET_BUFFER_OFFSET =
     sbs0ctrl_r32(bar1) & BA1V, the oracle's onu_register_read(*sbs0ctrl+8) & 0x00078000
     @0x5e878-0x5e890) — identical address arithmetic. reg_w32 is __raw_writel with no
     barrier, so nothing is lost, and the word loop's `i += 4` over-READ of up to 3
     bytes past the caller's frame goes away.
   OURS-ONLY REJECT DELETED, all three clauses. `len > 64` had to go — it would now fire
   on every multi-segment PDU, because the caller no longer pre-clamps. `lsa == NIL` and
   `!data` go with it because the oracle has NO guard here and BOTH callers already
   exclude both cases (ssb_data_write only ever passes an lsa fsqm_segment_alloc just
   returned and tested; ssb_cmd_write rejects `len > 64 || lsa == NIL || !cmd` itself),
   so keeping them meant an ours-only -1 that ssb_data_write would then have had to
   absorb — and absorbing it either loops or adds a second fsqm_segment_free call site,
   which is a two-binary callee-multiset divergence for a branch that cannot fire.
   ⚠ #346 does NOT apply: `lsa` is never reachable from an unprivileged ioctl payload —
   it is either allocator output or an already-validated internal argument. */
STATIC int ssb_seg_write_hdr_tag(const uint16_t lsa, const uint32_t len,
				 const uint8_t *data, const uint32_t *hdr,
				 const uint32_t tag)
{
	uint8_t *dst;
	int32_t space = ONU_GPE_BUFFER_SEGMENT_SIZE;	/* SIGNED — see above */
	int32_t rest;
	uint32_t hdr_len, consumed = 0;

	dst = (uint8_t *)(ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
			  (uint32_t)(lsa * ONU_GPE_BUFFER_SEGMENT_SIZE));

	if (hdr) {					/*@ oracle 0x5e894 beqz $16 */
		hdr_len = get_unaligned_be32(hdr);	/*@ oracle 0x5e89c lwl/lwr */
		if (hdr_len) {				/*@ oracle 0x5e8a4 beqz $6 */
			memcpy(dst, (const uint8_t *)hdr + 4, hdr_len);
			dst += hdr_len;			/*@ oracle 0x5e8c4 */
			space -= (int32_t)hdr_len;	/*@ oracle 0x5e8c8 */
		}
	}

	if (tag && space >= 16 && len >= 12) {		/* 0x5e8d0 / 0x5e8d8 / 0x5e8e0 */
		memcpy(dst, data, 12);			/* DA + SA, 0x5e8fc-0x5e92c */
		put_unaligned_be32(tag, dst + 12);	/* 0x5e930 / 0x5e938 */
		dst += 16;				/* 0x5e940 */
		data += 12;				/* 0x5e93c */
		space -= 16;				/* 0x5e944 */
		consumed = 12;				/* 0x5e948 */
	}

	rest = (int32_t)(len - consumed);		/*@ oracle 0x5e94c subu */
	if (rest > space)				/*@ oracle 0x5e950/0x5e954 */
		rest = space;
	if (rest <= 0)					/*@ oracle 0x5e958 blez */
		return (int)consumed;

	memcpy(dst, data, (size_t)rest);		/*@ oracle 0x5e964 */

	return (int)(consumed + (uint32_t)rest);	/*@ oracle 0x5e970 */
}

/*@ #FAITHFUL-999zzzzo0 (#365): ORACLE ssb_data_write @0x5fa60, 416 B, frame -0x48 ⇒
   ARG5 (hdr) at sp+0x58 and ARG6 (tag) at sp+0x5c ($20 = hdr @0x5faa4 — a DELAY SLOT,
   so unconditional; $21 = tag @0x5fa68).
   TWO behavioural changes, both consumed by our own callers:
     1. THE RETURN IS THE TOTAL BYTE COUNT, not 0. Four cases, every address re-read:
          tag=0 hdr=NULL : total = len              (0x5fab0, flag=0 @0x5fab8)
          tag≠0 hdr=NULL : total = len + 4          (0x5fac4 + 0x5facc, flag=1)
          tag=0 hdr≠NULL : total = len + hdr[0]     (0x5fbbc lwl/lwr + 0x5fbcc, flag=1)
          tag≠0 hdr≠NULL : total = len + hdr[0] + 4 (0x5fbac + 0x5fbb8 + 0x5facc)
        ⇒ total = len + (hdr ? hdr[0] : 0) + (tag ? 4 : 0), hdr[0] read UNALIGNED at
        both sites. ssb_iqueue_write/ssb_equeue_write put THIS value, not plen, into the
        SSB command's PLEN field and into the segment count.
     2. `segments` is COUNTED, not predicted. The oracle seeds $19 = 1 @0x5faf0 and
        increments it @0x5fb84 after each successful extra alloc, so the
        fsqm_segment_free on the failing path (@0x5fb64, $6 = $19 & 0xffff) releases
        exactly the chain built so far. SBB_SEG_GET(max_len) is not that number once a
        header or a tag has displaced source bytes into a later segment.
   ⚠ The `flag` at sp+0x18 (0x5fab8/0x5fad0/0x5fbc0) selects the FIRST segment's call
     site only, and it is 1 whenever hdr != NULL even if hdr[0] == 0 — harmless,
     because ssb_seg_write_hdr_tag re-tests hdr[0] itself (0x5e8a4). We express the same
     thing with `first`.
   ⚠ The two error exits are BARE -1 (0x5fba8, 0x5fb70) and print nothing; that was
     already the case here (999zzzzc6) and is unchanged. */
int ssb_data_write(const uint32_t max_len, const uint8_t *data,
		   uint32_t *hlsa, uint32_t *tlsa,
		   const uint32_t *hdr, const uint32_t tag)
{
	uint32_t i, len, segments = 1, total;
	int written, first = 1;
	const uint8_t *ptr;

	ptr = data;
	len = max_len;
	total = max_len;
	if (hdr)
		total += get_unaligned_be32(hdr);
	if (tag)
		total += 4;

	*hlsa = *tlsa = fsqm_segment_alloc();
	if (*tlsa == ONU_GPE_LLT_NIL) {
		/*@ #FAITHFUL-PORT(999zzzzc6): THE ORACLE PRINTS NOTHING HERE. Our two
		   ONU_DEBUG_ERR calls in this function are PRISTINE 4.5.0 CODE THAT 7.5.1
		   DELETED, so removing them is a RESTORATION and not a loss of observability.
		   THE MEASUREMENT IS A CENSUS OVER THE WHOLE FUNCTION, not a spot check: the
		   oracle's ssb_data_write @0x5fa60 is 416 B (ours 420) and its callee set across
		   all 0x1a0 bytes is exactly fsqm_segment_alloc 2x, fsqm_llt_write 2x,
		   fsqm_segment_free 1x and anon@0x5e844 2x, with ZERO onu_debug_print
		   relocations of any kind. Both of its error exits are BARE returns:
		   @0x5faec beq $4,$3 -> @0x5fba8 addiu $2,$zero,-0x1, and @0x5fb50 bne $2,$23
		   -> @0x5fb64 jal fsqm_segment_free -> @0x5fb70 addiu $2,$zero,-0x1.
		   THE CONDITION STAYS OBSERVABLE, which is what makes this safe to delete:
		   fsqm_segment_alloc itself prints the SAME string at the SAME level (its
		   addiu $4,$zero,0x2 @0x53b70 is level 2 = ERR) and THAT print is the oracle's,
		   so it stays. The user's r333/r334 dmesg carried these in PAIRS 6 ms apart for
		   exactly this reason: one of each pair was ours, one was stock's. */
		return -1;
	}

	do {
		/*@ #FAITHFUL-999zzzzo0: the FULL remaining length goes to the segment
		   writer, which clamps it (oracle 0x5fb0c/0x5fb28 move $5,$16), and only
		   the FIRST segment gets hdr/tag (the loop's back-edge j 0x5fb20 @0x5fb88
		   re-enters the hdr-less call site). `written` is the number of SOURCE
		   bytes it consumed (oracle 0x5fb3c subu $16,$16,$20). */
		written = ssb_seg_write_hdr_tag((uint16_t)*tlsa, len, ptr,
						first ? hdr : NULL,
						first ? tag : 0);
		first = 0;
		ptr += written;
		len -= (uint32_t)written;

		if (len) {
			i = *tlsa;
			*tlsa = fsqm_segment_alloc();
			if (*tlsa == ONU_GPE_LLT_NIL) {
				/*@ #FAITHFUL-PORT(999zzzzc6): print dropped, census above.
				   The fsqm_segment_free below IS THE ORACLE'S AND MUST STAY -
				   it is the only thing that makes this arm differ from the
				   first one. @0x5fb64 jal fsqm_segment_free sits between the
				   failed alloc's bne and the addiu $2,$zero,-0x1, i.e. stock
				   releases the PARTIAL CHAIN it has already built before it
				   gives up. Dropping it along with the print would turn a
				   noisy-but-correct path into a silent SEGMENT LEAK.
				   #FAITHFUL-PORT(999zzzzy8 ssb free order): a0 = the TAIL, a1 = the HEAD —
				   @0x5fb5c `andi $4,$21,0xffff' ($21 = the previous *tlsa, loaded
				   @0x5fb4c in the alloc's delay slot) and @0x5fb58 `lhu $5,0x2($fp)'
				   (*hlsa), matching fsqm_segment_free(tlsa, hlsa, …), whose OMQ word is
				   (a0 << 16) | a1 (@0x53dd4/@0x53df8) and ssb_iqueue_write's own call
				   below. Ours passed (*hlsa, i): head and tail swapped, so a partial
				   chain of >= 2 segments was handed back from its tail. */
				fsqm_segment_free((uint16_t)i, (uint16_t)*hlsa, segments, 0);
				return -1;
			}
			fsqm_llt_write(i, *tlsa);
			segments++;		/*@ oracle 0x5fb84 addiu $19,$19,1 */
		} else {
			fsqm_llt_write(*tlsa, ONU_GPE_LLT_NIL);
		}

	} while (len);

	return (int)total;		/*@ oracle 0x5fba0 move $2,$22 */
}

/*@ #B9-STATIC(999zzzzf1): the functions marked `static` in this file were GLOBAL and
   had no prototype anywhere (GCC 15 -Wmissing-prototypes). The ORACLE binds them
   LOCAL (or has no symbol at all), so `static` moves our symbol table TOWARD 7.5.1,
   it does not diverge from it. Each was measured to be referenced from exactly ONE
   translation unit before conversion. */
/*@ #FAITHFUL-999zzzzp7 (#372): ONE ARGUMENT, NOT THREE. 999zzzzk1 already established the
   oracle's own NAME for this function from the string it hands `onu_spin_lock_release`
   (`.rodata+0x1de24` "ssb_link0_write", $7 at @0x5f084); W277 4.2 then noticed the SIGNATURE was
   still ours and left it as a task. It is anon@0x5eef4 (460 B, `.text` 0x5eef4..0x5f0bf) and it
   takes exactly one argument:
     · `sw $4,0x40($sp)` @0x5ef00 is the ONLY incoming-argument spill in the prologue — a2/a3 are
       never read, and $5/$6/$7 are all reloaded as outgoing arguments before any use
       (`addiu $5,$zero,0x1` @0x5eefc, `addiu $6,$sp,0x10` @0x5ef04 for the lock get).
     · the LINK INSTANCE is baked in: every register access goes through the file-static `link`
       pointer's FIRST element (`lw $4,0x0($18)` @0x5ef68 / `lw $4,0x0($17)` @0x5efbc, both
       R_MIPS_LO16 `link` with addend 0), i.e. `link_port[0]`, never an indexed one.
     · the LENGTH is baked in as 4: `$fp = 4` @0x5ef58, `$22` starts at 2 (@0x5ef40) and steps by
       2 (@0x5ef68/@0x5f068), and the loop ends on `bne $22,$fp` @0x5f064 — two iterations of two
       words. The EOP test is `bne $20,$23` @0x5effc with `$23 = 2` (@0x5ef50), i.e. `i == len-2`
       with len 4, which is what our `i == len - 2` already computes for the only call there is.
     · the poll is `andi $2,$2,0x1f` @0x5ef7c on `link+0x20` with `$19 = 0x3e8` = 1000 tries
       (`bne $16,$19` @0x5ef88) — ours already.
     · the failure print is `onu_debug_print($LC2, 2, 0)` @0x5efa8 with `move $6,$zero` in the
       DELAY SLOT, and `$LC2` is '[link%d] no free TX link element' (fn_literals over
       0x5eef4+460). So the `%d` argument is the LITERAL 0, which is what `idx` was at the one
       call site — the text is unchanged, only its provenance is.
   ⚠ The oracle's SECOND caller, `ssb_equeue_reinsert` @0x5fde0, is ORACLE-DEAD (0 relocations of
     any type anywhere in the oracle, positive-controlled; coverage_ledger_onu.txt:740,
     DEVIATIONS.md ORACLE-DEAD list), so the single remaining caller here is not a missing edge. */
static int ssb_link0_write(const uint32_t *data)
{
	const uint32_t idx = 0;		/* oracle: `link[0]`, never indexed */
	const uint32_t len = 4;		/*@ oracle: `$fp = 4` @0x5ef58 */
	int ret = 0;
	uint32_t tmp, i, cnt;
	unsigned long flags = 0;
	unsigned long irqf;

	onu_spin_lock_get(&link_lock, ONU_LOCK_MODE_NONE, &flags);
	/*@ #FAITHFUL-FIX(ssb command exclusion) — DEVIATIONS §C (W411-05, W419): the 4-word LINK0
	   command is written from process context (OMCI send, loop-detect frame) and from the
	   netdev xmit (NET_TX softirq); the mode-NONE bracket above is only the CP0 hold-time
	   profiler on both sides (oracle @0x5eefc a1 = 1). IRQs off for the ~10 MMIO of one
	   command; register writes and their order are unchanged. */
	local_irq_save(irqf);

	for (i = 0; i < len;) {
		cnt = 0;
		do {
			tmp = link_r32_table(len, link_port[idx]) &
							LINK_LEN_LENX_MASK;
			cnt++;
		} while (tmp == 0 && cnt < 1000);
		if (cnt == 1000) {
			ONU_DEBUG_ERR("[link%d] no free TX link element", idx);
			ret = -1;
			break;
		}
		if (i == 0) {
			tmp = link_r32_table(ctrl, link_port[idx]);
			link_w32_table(tmp | LINK_CTRL_SOP, ctrl,
				       link_port[idx]);
		}
		if (i == len - 2) {
			tmp = link_r32_table(ctrl, link_port[idx]);
			link_w32_table(tmp | LINK_CTRL_EOP, ctrl,
				       link_port[idx]);
		}
		link_w32_table(data[i++], data0, link_port[idx]);
		link_w32_table(data[i++], data1, link_port[idx]);
	}
	local_irq_restore(irqf);

	/*@ #FAITHFUL-999zzzzk1: oracle a3 = "ssb_link0_write" (.rodata+0x1de24, $7 at @0x5f084) -- the
	   oracle's own name for this writer carries the link-instance digit, and since 999zzzzp7 the
	   C identifier matches the string it already passed. */
	(onu_spin_lock_release)(&link_lock, ONU_LOCK_MODE_NONE, flags,
				"ssb_link0_write");

	return ret;
}

STATIC int ssb_ictrlc_write(const uint8_t idx, const uint32_t len,
			    const uint32_t *data)
{
	int ret = 0;
	uint32_t tmp, i, cnt;
	unsigned long flags = 0;
	unsigned long irqf;

	if (idx > 1 || len < 2 || len % 2)
		return -1;

	onu_spin_lock_get(&ictrlc_lock, ONU_LOCK_MODE_NONE, &flags);
	/*@ #FAITHFUL-FIX(ssb command exclusion) — same as ssb_link0_write: host/exc xmit (softirq)
	   vs the aging-trigger kthread and FIO_GPE_ICTRLC_WRITE (oracle @0x5ed24 a1 = 1). */
	local_irq_save(irqf);

	for (i = 0; i < len;) {
		cnt = 0;
		do {
			tmp = ictrlc_r32_table(len, ictrlc_port[idx]) &
							ICTRLC_LEN_LENX_MASK;
			cnt++;
		} while (tmp == 0 && cnt < 1000);

		if (cnt == 1000) {
			ONU_DEBUG_ERR(	"[ictrlc%d] no free TX link element",
					idx);
			ret = -1;
			break;
		}
		if (i == 0)
			ictrlc_w32_table_mask(	0, ICTRLC_CTRL_SOP, ctrl,
						ictrlc_port[idx]);
		if (i == len - 2)
			ictrlc_w32_table_mask(	0, ICTRLC_CTRL_EOP, ctrl,
						ictrlc_port[idx]);

		ictrlc_w32_table(data[i++], data0, ictrlc_port[idx]);
		ictrlc_w32_table(data[i++], data1, ictrlc_port[idx]);
	}
	local_irq_restore(irqf);

	onu_spin_lock_release(&ictrlc_lock, ONU_LOCK_MODE_NONE, flags);

	return ret;
}

STATIC int ssb_octrlc_write(const uint32_t *data)
{
	uint32_t tmp, cnt;

	octrlc_w32(OCTRLC_CTRL_RSR | OCTRLC_CTRL_RSX | OCTRLC_CTRL_BMX, ctrl);

	cnt = 0;
	do {
		tmp = octrlc_r32(len) & OCTRLC_LEN_LENX_MASK;
		cnt++;
	} while (tmp == 0 && cnt < 1000);
	if (cnt == 1000) {
		ONU_DEBUG_ERR("[octrlc] no free TX link element");
		return -1;
	}
	octrlc_w32_mask(0, OCTRLC_CTRL_SOP | OCTRLC_CTRL_EOP, ctrl);
	octrlc_w32(data[0], data0);
	octrlc_w32(data[1], data1);
	octrlc_w32(0, ctrl);

	return 0;
}

/*  OMCI data is sent by writing the data into a segment of the shared buffer
    (SSB). The buffer segment address is then handed over to the Egress Queue
    Manager (TMU).
    The egress queue number is defined by
    n = ONU_GPE_EGRESS_QUEUE_OMCI if only a single queue is used or by
    n = ONU_GPE_EGRESS_QUEUE_OMCI_LOW and n = ONU_GPE_EGRESS_QUEUE_OMCI_HIGH
    if separate queues are used for high and low priority OMCI messages.

    Hardware Programming Details
    - Get a free segment of the SSB from the FSQM
      Logical Segment Address = FSQM.OMQ.LSA
    - Write the OMCI data to the SSB segment
    - Send an enqueue command to the TMU
*/
/*
	QOSL = 48D
(OMCI payload length, including CRC field)
PDUT = 1 (OMCI)
IPN = 7 (ingress port number is dont care)
TICK = 0 (no ticketing is performed on the OMCI traffic)
R = 0 (no re-sequencing)
U = 0 (no calendar update)
C = 1 (send command to TMU)
CMD = 1 (unicast)
COL = 1 (green)
PLEN = 44D (OMCI data length in SSB for short OMCI, not including the CRC;
in case of longer OMCI messages according to the actual length)
TLSA = logical segment number of the last OMCI data segment in the SSB
HLSA = logical segment number of the first OMCI data segment in the SSB
(for short OMCI messages TLSA and HLSA are equal)
This message is then sent to the Link 1 Interface according
	*/
/*@ #FAITHFUL-999zzzzo0 (#365): ORACLE ssb_equeue_write @0x5fca8, 312 B, frame -0x48 ⇒
   src at sp+0x58 (0x5fcc0), hdr at sp+0x5c (0x5fcb0 -> sw 0x10($sp) @0x5fcd4) and tag at
   sp+0x60 (0x5fcb4 -> sw 0x14($sp) @0x5fcdc). Argument POSITIONS are identical to
   ssb_iqueue_write; only a0/a1/a2's meanings differ.
   ⭐ THIS is the writer the 802.1Q tag actually reaches the wire through: with the
   shipped .rodata port table every path into ssb_iqueue_write passes tag == 0, while
   lct0-3 pass 0x81000000|tci and `dbc` passes the constant 0x81000000 (W274 §2.3,
   re-derived in W277 §2 from the table's file bytes at .rodata+0x1E2A4).
   TWO fields move from `plen` to ssb_data_write's TOTAL, and both are visible on the
   wire the moment a tag is inserted:
     · QOSL = total + 4   (0x5fd5c addiu $5,$16,0x4 ; $16 = the return, 0x5fd08)
     · PLEN = total       (0x5fd94 andi $16,$16,0xffff)
   and the guard is `bltz` (0x5fd04), i.e. NEGATIVE means failure — a zero-length write
   legitimately returns 0. */
int ssb_equeue_write(const uint32_t qid, const uint32_t gem_port_index,
		     const uint32_t pdu_type,
		     const uint32_t plen, const uint8_t *data,
		     const uint32_t *hdr, const uint32_t tag)
{
	int ret = 0;
	uint32_t hlsa, tlsa, total;
	uint32_t tmp[4] = {0,0,0,0};
	uint32_t qosl;
	const uint32_t ipn = 7;
	const uint32_t col = 1;
	const uint32_t cmd = 1;
	const uint32_t gpix = (uint32_t)gem_port_index;

	ret = ssb_data_write(plen, data, &hlsa, &tlsa, hdr, tag);

	if (ret < 0)
		return ret;

	total = (uint32_t)ret;
	qosl = total + 4;

	/*@ #FAITHFUL-PORT(473 ssb print texts) — 999zzzzzzzzz88993, W593: 7.5.1's $LC7 with (head, tail, the writer's
	   return, tag) @0x5fd0c-0x5fd24 */
	ONU_DEBUG_MSG("ssb_equeue_write: hlsa %x tlsa %x plength %d tag %x",
		      hlsa, tlsa, (int)total, tag);

	tmp[0] |= RVAL(ipn, IPN);
	tmp[0] |= RVAL(pdu_type, PDUT);
	tmp[0] |= RVAL(qosl, QOSL);
	tmp[1] |= RVAL(qid, QID);
	tmp[2] |= RVAL(hlsa, HLSA);
	tmp[2] |= RVAL(tlsa, TLSA);
	tmp[3] |= RVAL(total, PLEN);	/*@ #FAITHFUL-999zzzzo0: total, not plen */
	tmp[3] |= RVAL(gpix, GPIX);
	tmp[3] |= RVAL(col, COL);
	tmp[3] |= RVAL(cmd, CMD);
	tmp[3] |= REQ_C;

	ret = ssb_link0_write(tmp);	/*@ #FAITHFUL-999zzzzp7: oracle `jal 0x5eef4` @0x5fda8/0x5fdb8, a0 = &cmd */
	/*@ #FAITHFUL-FIX(ssb equeue free on failure) — DEVIATIONS §C (W403 LL-11, W146 §4.5,
	   TASKS #421 D9, W423). The oracle returns the LINK0 writer's result straight from the
	   epilogue (@0x5fdb8 `jal 0x5eef4', no fsqm_segment_free anywhere in 0x5fca8+312), so when
	   ssb_link0_write gives up ("[link0] no free TX link element", its 1000-poll timeout) the
	   segment chain ssb_data_write built above is never enqueued and never freed: every such ERR
	   line leaked ceil(total/64) segments of the 0x4800 pool. The ingress twin ssb_iqueue_write
	   frees on the same failure (oracle @0x60008-0x60028: tlsa, hlsa, ceil(total/64), 0) and
	   this is that call. ceil(total/64) is the chain length ssb_data_write allocated whenever
	   the tag it counts was inserted — true on every shipped egress path (hdr[0] == 0; the lct
	   tag goes into frames of >= 12 bytes). ⚠ If the timeout struck after the first two words
	   (SOP set, no EOP) a half command stays in the LINK FIFO, as before; freeing here makes the
	   assumption the oracle's ingress twin makes for ICTRLC — that a command without EOP
	   enqueues nothing (INFERENCE, not documented in-tree). Success path unchanged. */
	if (ret != 0)
		fsqm_segment_free((uint16_t)tlsa, (uint16_t)hlsa,
				  SBB_SEG_GET(total), 0);

	return ret;
}

/**
    QID
        - Ingress queue of CPU for data in upstream direction (to the OLT)
	  ONU_GPE_INGRESS_QUEUE_CPU_US (4)
        - Ingress queue of CPU for data in downstream direction (to the LAN
          ports) ONU_GPE_INGRESS_QUEUE_CPU_DS (8)

*/
/*@ #FAITHFUL-999zzzzo0 (#365): ORACLE ssb_iqueue_write @0x5fef0, 356 B, frame -0x40 ⇒
   src at sp+0x50 (0x5ff6c), hdr at sp+0x54 (0x5ff68 -> sw 0x10($sp) @0x5ff70) and tag at
   sp+0x58 (0x5ff74 -> sw 0x14($sp) @0x5ff84, a jal DELAY SLOT so unconditional). Both are
   forwarded verbatim to ssb_data_write as ARG5/ARG6.
   As with the egress writer, the length that reaches the hardware is ssb_data_write's
   RETURN, not plen: 0x5ff8c move $16,$2 (delay slot of the bltz, unconditional) overwrites
   the saved plen, 0x5ffdc andi $17,$16,0xffff becomes cmd[3]{15:0}, and 0x60018-0x60024
   derive the free count as ceil($16/64) = (total-1)>>6 + 1 (with the total==0 case jumping
   to a count of 0 @0x60010) — exactly our SBB_SEG_GET(total).
   ⚠ The guard is `bltz` @0x5ff88, not != 0.
   ⚠ With the shipped .rodata both of our callers pass NULL/0 here (gpe_iqueue_write_debug
   @0x28f40/0x28f48; net_pdu_write's ingress arm passes descriptor A whose word0 is written
   once, to 0, @0x67bf4). Porting the argument set anyway is binding rule 2: a call-graph
   and argument-set divergence is a divergence whatever today's constants are. */
int ssb_iqueue_write(const uint32_t qid, const uint32_t gem_port_index,
		     const uint32_t pdu_type,
		     const uint32_t plen, const uint8_t *data,
		     const uint32_t *hdr, const uint32_t tag)
{
	int ret = 0;
	uint8_t ictrlc_idx;
	uint32_t hlsa, tlsa, total;
	uint32_t gpix = gem_port_index;
	uint32_t tmp[4] = {0};

	if (pdu_type != GPE_PDU_TYPE_ETH)
		return -1;

	if (qid == ONU_GPE_INGRESS_QUEUE_CPU_US) {
		ictrlc_idx = 0;
	} else if (qid == ONU_GPE_INGRESS_QUEUE_CPU_DS) {
		ictrlc_idx = 1;
	} else {
		return -1;
	}

	if (iqm_is_backpressure_asserted(qid)) {
		ONU_DEBUG_ERR(	"ssb_iqueue_write: can't write ingress queue "
				"BP asserted");
		return -1;
	}

	ret = ssb_data_write(plen, data, &hlsa, &tlsa, hdr, tag);
	if (ret < 0)			/*@ #FAITHFUL-999zzzzo0: bltz @0x5ff88 */
		return ret;

	total = (uint32_t)ret;

	ONU_DEBUG_MSG("ssb_iqueue_write: hlsa %x tlsa %x", hlsa, tlsa);

	tmp[0] |= RVAL(pdu_type, PDUT);
	/* Set Head and Tail, NLSA field set to 0 by default*/
	tmp[2] |= RVAL(hlsa, HLSA);
	tmp[2] |= RVAL(tlsa, TLSA);
	tmp[3] |= RVAL(total, PLEN);	/*@ #FAITHFUL-999zzzzo0: total, not plen */
	tmp[3] |= RVAL(gpix, GPIX);

	/* Send ENQUEUE_REQUEST message*/
	ret = ssb_ictrlc_write(ictrlc_idx, 4, tmp);
	if (ret != 0) {
		/*@ #FAITHFUL-999zzzzo0: ceil(total/64), oracle 0x60018-0x60024 */
		fsqm_segment_free((uint16_t)tlsa, (uint16_t)hlsa,
				  SBB_SEG_GET(total), 0);
		return ret;
	}

	return 0;
}

int ssb_cmd_write(const uint16_t lsa, const uint32_t len, const uint8_t *cmd)
{
	int ret = 0;
	uint32_t tmp[4] = {0};

	if (len > ONU_GPE_BUFFER_SEGMENT_SIZE || lsa == ONU_GPE_LLT_NIL || !cmd)
		return -1;

	if (iqm_is_backpressure_asserted(ONU_GPE_INGRESS_QUEUE_CPU_DS)) {
		/*@ #FAITHFUL-PORT(473 ssb print texts): 7.5.1's own text ($LC11 @0x600b8), not the iqueue one */
		ONU_DEBUG_ERR(	"ssb_cmd_write: can't write ingress queue "
				"BP asserted");
		return -1;
	}

	/*@ #FAITHFUL-999zzzzo0: ORACLE ssb_cmd_write calls the same segment writer with
	   a3 = 0 (hdr) @0x600d4 and ARG5 = 0 (tag) @0x600c4 — it can never exercise the
	   header or tag paths — and then rejects with -1 unless the writer consumed the
	   WHOLE command (0x600d8 bne $2,$17 -> 0x600c0 addiu $2,$zero,-1). */
	if (ssb_seg_write_hdr_tag(lsa, len, cmd, NULL, 0) != (int)len)
		return -1;

	tmp[0] |= RVAL(GPE_PDU_TYPE_CMD, PDUT);
	tmp[2] |= RVAL((uint32_t)lsa, HLSA);
	tmp[2] |= RVAL((uint32_t)lsa, TLSA);
	tmp[3] |= RVAL(len, PLEN);
	tmp[3] |= RVAL(0xFF, GPIX);

	/* Send ENQUEUE_REQUEST message*/
	ret = ssb_ictrlc_write(1, 4, tmp);
	if (ret != 0)
		return ret;

	return ret;
}

/** The OMCI messages can be received either directly from the OMCI ingress
    queue (before SCE processing) or from one or two egress queues (one per
    OMCI priority, after SCE processing).

    The first revision of this function supports only default-size OMCI messages
    (48 byte).
    \todo larger OMCI message support shall be added later if needed

    Note: The raw data format is different in ingress and egress queues.

    Hardware Programming Details - Read from Egress Queue
    - Send a "schedule request" command to the TMU, with the given egress
      port number, either
      - ONU_GPE_EGRESS_QUEUE_OMCI or
      - ONU_GPE_EGRESS_QUEUE_OMCI_LOW or
      - ONU_GPE_EGRESS_QUEUE_OMCI_HIGH
      The "request identifier" is set to "CPU", the coprocessor identifier is
      set to "TMU", the command code is "schedule request".
    - Read the corresponding "schedule response"
      The response request delivers
      - SEGL: number of 64-byte data segments; shall be 2 for 48-byte OMCI
        (1 header segment and one tail segment), else return an error code.
      - HLSA: Logical segment address of the header segment; this is a pointer
        to a segment within the SSB (Shared Segment Buffer).
      - TLSA: Logical segment address of the tail segment
      - HDRL: Header length; we need to distinguish if HDRL =< 64 (then we have
        a single header segment) or if HDRL > 64 (then we have multiple header
        segments.
      - OFFS: Offset; this defines the number of bytes that must be skipped in
        the segment that follows the (last) header segment. We need a case check
        here, if OFFS > 64 we have more than one segment to skip.
      - PDUT: PDU type, must be OMCI, else return an error code

      Other return values are of no interest here and shall be ignored.
    - Read the data segments from the SSB.
    - Free the data segments by writing to
      FSQM.IMQ.TLSA = TLSA
      FSQM.IMQ.HLSA = HLSA
      t.b.d.        = SEGL
    - Reassemble the data segments and return the message in nOMCI_Message[]
      according to the description in chapter
      "OMCI Data Reception  Default Size" of the UMPR.
*/
#if 0
int ssb_equeue_read(const uint8_t qid, const uint32_t max_len, uint8_t *data,
		    uint32_t *ret_len)
{
	int ret = -1;
	(void)qid;

	memset(data, 0, max_len);
	*ret_len = 0;

	return ret;
}
#endif

/*@ ════════════════════════════════════════════════════════════════════════════════════════════
   THE SBS0RAM SEGMENT MARCH SELF-TEST — #FAITHFUL-999zzzzs2 (task #376; decode W310, W109, W119;
   every span re-read from the oracle 2026-09-11). Two roots reach it, both explicit and on demand:
   ioctl FIO_ONU_SSB_CHECK (0xc0440115, table row 21) and the CLI verb `onusc`/`onu_ssb_check`.
   Nothing runs it at boot: the vendor's ssb_check.sh is neither shipped nor enabled (W310 §6.3) and
   no shipped userland binary carries the ioctl number (TASKS #376, 2026-09-11 scan).

   WHAT IT DOES (oracle ssb_segm_test_range @0x6090c, march anon@0x5eaf4, W310 §4/§6): pops a
   segment from the FSQM free pool, writes each of six patterns (or the caller's one) into its
   16 words FIVE times with sleeps of 5/55/105/155/205 ms, reads back five times per write, records
   the first mismatch signature per word and a 16-bit failed-word bitmap. A PASSING segment goes
   back to the pool; a FAILING one is NEVER returned (deliberate — "not released"): the failed words'
   nibbles become RAR (redundancy) entries via get_slices_addresses + ssb_rar_set, and the segment
   is re-tested until it passes (bit 17 "repaired using RAR") or the nine RAR slots run out
   (bit 16 "hold"). The march does NOT save/restore the segment: it came from the free pool, so no
   live queue data is touched (W310 §4.1, every load/store of the 412-byte span enumerated).
   COST: 525 ms of IFXOS_MSecSleep per segment, LOCKLESS (0 onu_spin_lock_* relocations across the
   12 spans, W310 §1.2) — so it must stay in a sleepable context and must never take our lock.
   ⛔ seg_num is narrowed to 8 bits (`andi 0xff` @0x1f5ec AND @0x60934): a request for 300 tests 44.

   STORAGE (W310 §2.2/§3): the oracle keeps a per-segment status word at onu_control+0x13650,
   0x4800 = 18432 entries x 4 B = 73,728 B, and seven counters at onu_control+0x25650..0x2565c.
   Divergent onu_control offsets become FILE-STATIC (CLAUDE.md PROCESS 17); the widths are the
   oracle's so the wraps match (three u8 counters wrap silently, as stock's do).

   ⛔ #FAITHFUL-DEVIATION(ssb status bound) — the ONE place this port is not byte-faithful, and it
   prevents memory corruption. The oracle indexes the status table with the FSQM segment number and
   NO bound (W310 §2.1: no sltiu in the write sites @0x60a00/@0x60b48/@0x5eca8). The table has
   0x4800 entries; the allocator's ceiling is min(cfg_tail, 0x4C00 - reserved_segs) - 1, which is
   0x47FF under the default configuration but up to 0x4BFF for two of the sixteen possible
   reserved-segment values (W310 §2.4/§2.5) — 4 KB past the table, over every counter and 0xFF0 B
   past onu_control. We clamp: a segment index >= 0x4800 skips the STATUS-TABLE update only; the
   test itself, the counters, the pool handling and the reply are unchanged, so in-range behaviour
   is byte-identical. Registered in DEVIATIONS.md §A.

   ⛔ #FAITHFUL-DEVIATION(ssb rar scan bound) — the RAR placement scan (anon@0x6084c, @0x608ac-
   0x608c0) walks rar[i] until it finds a zero slot with only `andi 0xff` on i, i.e. it can READ
   up to 0x3DC B past the 36-byte rar[] on its 0x50-byte frame. It is UNREACHABLE: the scan runs
   only after `free_slots >= count` (@0x60894-0x60898), and every zero slot it consumes is inside
   rar[0..8], so i never reaches 9 before `count` slots are placed. We add `i < 9`, which changes
   nothing in any reachable state and keeps the oracle's own `sltiu 0x9` store guard.
   ════════════════════════════════════════════════════════════════════════════════════════════ */

#include "drv_onu_abi751.h"	/* onu_ssb_check prototype (ABI row 21) */
#include "ifxos_time.h"	/* IFXOS_MSecSleep — the march sleeps 5..205 ms between passes */
#include "drv_onu_reg_base.h"	/* ONU_SBS0RAM_BASE, ONU_SBS0CTRL_BASE */

/*@* oracle onu_control+0x13650, 0x4800 words (W310 §2.2, four derivations). Layout of one word,
    big-endian in the oracle and identical as a host u32 here (W310 §3.1):
    [31:18] 14-bit check counter · [17] repaired using RAR and released · [16] hold ·
    [15:0] failed-word bitmap (bit i = word i of the 16-word segment mismatched) */
static uint32_t ssb_seg_status[ONU_GPE_LLT_MAX];
/*@* the seven tail counters, oracle onu_control+0x25650.. (W310 §3.2) — SAME WIDTHS as stock */
/*@ +0x25650, the "test running" byte, is NOT carried: the oracle STORES it at three sites (@0x1f568,
   @0x1f67c, @0x609a4) and LOADS it nowhere (0 loads of 0x5650(...) module-wide, measured 2026-09-11),
   so it is write-only state with no observable behaviour; a file-static copy would be eliminated by
   GCC and flagged by static_audit as inert. User ruling 2026-09-08: no porting of behaviour-free bugs. */
static uint8_t  ssb_failed_segments;	/* +0x25651: "failed segments found" (wraps at 256 like stock) */
static uint8_t  ssb_failed_words;	/* +0x25652: "failed words found" */
static uint8_t  ssb_fixed_rar;		/* +0x25656: "segments fixed - RAR" */
static uint16_t ssb_fixed_hold;		/* +0x25658: "segments fixed - hold" */
static uint16_t ssb_checked_once;	/* +0x2565a: segments whose counter ever reached 1 */
static uint16_t ssb_last_segment;	/* +0x2565c: the /proc listing's window anchor */

/*@* the 70-byte test record, oracle sp+0x10..0x55 (memset 0x46). Packed because the oracle reads
    and writes psa and the signatures with lwl/lwr/swl/swr; the mask is a big-endian byte pair. */
struct ssb_test_record {
	uint32_t psa;		/* +0x00 segment address in SBS0RAM (KSEG1) */
	uint32_t sig[16];	/* +0x04 first mismatch signature per word: pattern ^ readback */
	uint8_t mask_hi;	/* +0x44 failed-word bitmap, high byte */
	uint8_t mask_lo;	/* +0x45 failed-word bitmap, low byte */
} __attribute__((packed));

static inline uint16_t ssb_rec_mask(const struct ssb_test_record *rec)
{
	return (uint16_t)((rec->mask_hi << 8) | rec->mask_lo);
}

/*@* psa = 0xBF200000 + (sbs0ctrl[8] & 0x00078000) + seg * 64 — the oracle's KSEG1 constant
    (`lui 0xbf20`, three sites: march @0x5eb48, ssb_checked @0x4b5e0, ssb_statistics @0x4b768) is
    ONU_SBS0RAM_BASE here; KSEG1 is architectural, so no ioremap is involved on 6.12 either. */
static uint32_t ssb_segment_psa(const uint32_t seg)
{
	/*@ #FAITHFUL-PORT(442): the oracle reads BAR1 through its mapped `sbs0ctrl` pointer (@0x5eb2c lui/lw
	   sbs0ctrl; @0x5eb40 addiu 0x8; jal onu_register_read) — same address as the old literal. */
	uint32_t base = sbs0ctrl_r32(bar1);

	return ONU_SBS0RAM_BASE + (seg << 6) + (base & 0x00078000);
}

/*@* the march kernel, oracle anon@0x5eaf4 (412 B, W310 §4.1).
    \return -1 for the empty-pool sentinel, else the number of words that got a NEW signature */
static int ssb_segm_test(const uint32_t seg, const uint32_t pattern,
			 struct ssb_test_record *rec)
{
	volatile uint32_t *psa, *p;
	uint32_t sleep_ms = 5, new_sig = 0, w, v, mask;
	unsigned int pass;

	if (seg == ONU_GPE_LLT_NIL)	/*@ the ONLY input test @0x5eb24 */
		return -1;
	psa = (volatile uint32_t *)ssb_segment_psa(seg);
	rec->psa = (uint32_t)psa;
	ONU_DEBUG_MSG("SSB test buffer #%d psa=%p", seg, psa);
	for (;;) {
		/*@ 16 words := pattern (@0x5eb9c-0x5eba4: three instructions, `sw` only — no save) */
		for (p = psa; p != psa + 16; p++)
			*p = pattern;
		IFXOS_MSecSleep(sleep_ms);
		/*@ five read passes per write pass (@0x5ebb8 $8 = 5, 16-bit decrement @0x5ec24) */
		for (pass = 5; pass != 0; pass = (pass - 1) & 0xffff) {
			for (w = 0; w < 16; w++) {
				v = psa[w];
				if (pattern == v)
					continue;
				mask = (uint32_t)(ssb_rec_mask(rec) | (1u << w)) & 0xffff;
				rec->mask_hi = (uint8_t)(mask >> 8);
				rec->mask_lo = (uint8_t)mask;
				if (rec->sig[w] != 0)	/*@ first signature per word only @0x5ebf8 */
					continue;
				new_sig++;
				rec->sig[w] = pattern ^ psa[w];	/*@ a SECOND read @0x5ec08 */
			}
		}
		sleep_ms += 0x32;	/* 5, 55, 105, 155, 205 — then 255 terminates: 5 write passes */
		if (sleep_ms == 0xff)
			break;
	}
	return (int)new_sig;
}

/*@* the statistics updater, oracle anon@0x5ec90 (76 B, W310 §3): two u8 counters + the status
    word's LOW halfword := the failed-word bitmap */
static void ssb_segm_stat_update(const struct ssb_test_record *rec, const uint8_t n_failed,
				 const uint32_t seg)
{
	ssb_failed_words = (uint8_t)(ssb_failed_words + n_failed);
	ssb_failed_segments++;
	if (seg < ONU_GPE_LLT_MAX)	/* ssb status bound — see the deviation note above */
		ssb_seg_status[seg] = (ssb_seg_status[seg] & 0xffff0000u) | ssb_rec_mask(rec);
}

/*@* oracle ssb_segm_tst_rslt_print @0x6015c (192 B): 19 lines at ERR per failed segment */
void ssb_segm_tst_rslt_print(const struct ssb_test_record *rec)
{
	uint32_t w;

	ONU_DEBUG_ERR("SSB test - failed segment found");
	ONU_DEBUG_ERR("    segment address:  0x%08X", rec->psa);
	ONU_DEBUG_ERR("    failed words positions:  0x%04x", ssb_rec_mask(rec));
	for (w = 0; w < 16; w++)
		ONU_DEBUG_ERR("    word at address 0x%08X: 0x%08X", rec->psa + 4 * w, rec->sig[w]);
}

/*@* oracle get_slices_addresses @0x6076c (224 B, W119 §Q3 re-confirmed): one RAR word per nonzero
    nibble of the failed-word bitmap, out[n] = 0x00020000 | ((nibble_index + (psa >> 4)) & 0x1FFFF).
    \param count receives the number of words written (u8, at most 4) */
void get_slices_addresses(const struct ssb_test_record *rec, uint32_t *out, uint8_t *count)
{
	uint32_t i, mask = ssb_rec_mask(rec);
	uint8_t n = 0;

	for (i = 0; i < 4; i++) {
		if (((mask >> (4 * i)) & 0xf) == 0)
			continue;
		out[n] = 0x00020000u | ((i + (rec->psa >> 4)) & 0x1ffff);
		ONU_DEBUG_ERR("calculated RAR value: 0x%08x", out[n]);
		n = (uint8_t)(n + 1);
	}
	*count = n;
}

/*@* the RAR retirement helper, oracle anon@0x6084c (192 B; get_free_rars_count and
    prepare_rar_to_write inlined verbatim, W310 §1.2). Reads the 9 RAR registers back, counts the
    free (zero) slots, and places the segment's slices into the first free slots — only slots whose
    current value is zero are ever written (@0x608c0), so existing RAR entries are preserved.
    \return 0 = RAR programmed (re-test the segment) · 2 = not enough free RAR slots (hold) */
static int ssb_segm_rar_retire(const struct ssb_test_record *rec)
{
	uint32_t rar[9], slices[4];
	uint32_t k, i = 0;
	uint8_t count, free_slots = 9, placed;

	get_slices_addresses(rec, slices, &count);
	ssb_rar_get(rar);
	for (k = 0; k < 9; k++)
		if (rar[k] != 0)
			free_slots = (uint8_t)(free_slots - 1);
	if (free_slots < count)
		return 2;
	for (placed = 0; placed != count; placed = (uint8_t)(placed + 1)) {
		/* ssb rar scan bound: `i < 9` is ours; unreachable difference, see the note above */
		while (i < 9 && rar[i] != 0)
			i = (i + 1) & 0xff;
		if (i < 9)	/*@ the oracle's own store guard, `sltiu $4,$2,0x9` @0x608c8 */
			rar[i] = slices[placed];
	}
	ssb_rar_set(rar);
	return 0;
}

/*@* oracle ssb_segm_test_range @0x6090c (808 B, W310 §6.1 step table).
    \param seg_count  segments to test (narrowed to 8 bits, `andi 0xff` @0x60934)
    \param pattern    0 = sweep the six patterns, stopping at the first that fails; else this one
    \param masks      ring of `ring` failed-word bitmaps  (the CLI calls these "patterns")
    \param addrs      ring of `ring` segment addresses   (the CLI's "dmgd_cell_addr")
    \param ring       ring length; both roots pass 8. Never zero-checked, as in the oracle.
    \return the failed-segment count, or -1 when the free pool is empty */
int ssb_segm_test_range(uint32_t seg_count, const uint32_t pattern, uint32_t *masks,
			uint32_t *addrs, const uint32_t ring)
{
	/*@ the six patterns in the oracle's order, built on the stack @0x60910-0x6096c */
	uint32_t patterns[6] = { 0xFFFFFFFF, 0x00000000, 0x55555555, 0xAAAAAAAA,
				 0x33333333, 0xCCCCCCCC };
	struct ssb_test_record rec;
	uint32_t failed = 0, i = 0, seg = 0;
	unsigned int p;
	int r, rr;

	seg_count &= 0xff;
	rec.psa = 0;	/*@ the oracle prints an uninitialised sp+0x10 when seg_count == 0 (MSG level, silent) */
	/*@ @0x609a4 stores the never-read "test running" byte — see the storage note above */
	ONU_DEBUG_MSG("SSB test for %d segments START", seg_count);
	while (i != seg_count) {
		seg = fsqm_segment_alloc();
		if (seg == ONU_GPE_LLT_NIL) {
			ONU_DEBUG_ERR("SSB test - no free segment");
			return -1;
		}
		memset(&rec, 0, sizeof(rec));	/*@ @0x60a10 — ABOVE the re-test target */
retest:
		ONU_DEBUG_MSG("SSB segment #%d under test", seg);
		if (pattern != 0) {
			r = ssb_segm_test(seg, pattern, &rec);
		} else {
			r = 0;
			for (p = 0; p < 6; p++) {
				r = ssb_segm_test(seg, patterns[p], &rec);
				if (r != 0)	/*@ stop at the first failing pattern @0x60ab0 */
					break;
			}
		}
		if (r != 0) {
			failed++;
			if ((r & 0xff) != 0)
				ssb_segm_stat_update(&rec, (uint8_t)(r & 0xff), seg);
			ssb_segm_tst_rslt_print(&rec);
		}
		/*@ the 14-bit check counter (+1, `andi 0x3fff`) in the HIGH halfword only @0x60ac4-0x60adc;
		   the "checked at least once" counter moves when it transitions to 1 @0x60ae4 */
		if (seg < ONU_GPE_LLT_MAX) {	/* ssb status bound — see the deviation note above */
			uint32_t w = ssb_seg_status[seg];
			uint32_t cnt = ((w >> 18) + 1) & 0x3fff;

			w = (w & ~(0x3fffu << 18)) | (cnt << 18);
			ssb_seg_status[seg] = w;
			if (cnt == 1)
				ssb_checked_once++;
		}
		ssb_last_segment = (uint16_t)seg;	/*@ delay slot @0x60afc: BOTH paths */
		if (r == 0) {
			fsqm_segment_free(seg, seg, 1, 0);	/*@ PASS: back to the pool @0x60b0c */
		} else {
			rr = ssb_segm_rar_retire(&rec);
			if (rr != 0) {
				ONU_DEBUG_ERR("   -faulty segment #%d not released", seg);
				if (seg < ONU_GPE_LLT_MAX)
					ssb_seg_status[seg] |= 1u << 16;	/* hold */
				ssb_fixed_hold++;
			} else {
				ONU_DEBUG_ERR("SSB segment #%d under repeated check", seg);
				if (seg < ONU_GPE_LLT_MAX)
					ssb_seg_status[seg] |= 1u << 17;	/* repaired using RAR */
				ssb_fixed_rar++;
				/*@ `j 0x60a1c` @0x60b98: re-test the SAME segment, record NOT cleared, so the
				   signatures and the bitmap accumulate. Terminates because each round consumes
				   RAR slots and the helper returns 2 once free_slots < count (W310 §4.4). */
				goto retest;
			}
		}
		addrs[i % ring] = rec.psa;		/*@ @0x60bd4 */
		masks[i % ring] = ssb_rec_mask(&rec);	/*@ @0x60bd8 */
		i++;
	}
	/* three conversions, two loaded: the oracle's third vararg is the record itself, i.e. psa
	   again — passed explicitly here so the line reads the same */ /*@ W310 §5.4 */
	ONU_DEBUG_MSG("Last checked segment #%d (0x%08X): %p", seg, rec.psa, (void *)rec.psa);
	return (int)failed;
}

/*@* ABI row 21 / CLI onusc — oracle onu_ssb_check @0x1f544 (344 B, W310 §5.1). SINGLE literal-0
    return: a pool-empty -1 travels as DATA in out[0] (0xFFFFFFFF), never as a status. Inputs are
    read BEFORE the first output store, so in == out aliasing stays safe (@0x1f56c/0x1f5d0/0x1f5d4
    precede @0x1f618). Reply, 68 B: [0] failed-segment count · [1..8] the failed-word bitmaps ·
    [9..16] the segment addresses (W310 §5.2 — the CLI help's "patterns"/"dmgd_cell_addr" labels). */
enum onu_errorcode onu_ssb_check(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *param_in = (const uint32_t *)in;
	uint32_t *param_out = (uint32_t *)out;
	uint32_t masks[8] = { 0 }, addrs[8] = { 0 };
	uint32_t seg_num, pattern;
	unsigned int k;
	int r;

	(void)p_dev;
	/*@ @0x1f568 / @0x1f67c store and clear the never-read "test running" byte — see the storage note */
	ONU_DEBUG_MSG("SSB check start for %d segments", param_in[0]);
	seg_num = param_in[0];
	pattern = param_in[1];
	r = ssb_segm_test_range(seg_num & 0xff, pattern, masks, addrs, 8);
	if (r != 0)
		ONU_DEBUG_WRN("SSB check found %d memory errors", r);
	else
		ONU_DEBUG_MSG("SSB check found no errors");
	param_out[0] = (uint32_t)r;
	for (k = 0; k < 8; k++) {
		param_out[1 + k] = masks[k];
		param_out[9 + k] = addrs[k];
	}
	return (enum onu_errorcode)0;
}

#if defined(INCLUDE_DUMP)

/*@ ── the four /proc reporters of the self-test, oracle .data dump table rows +0x648..+0x684
   (W310 §3.3), file-static readers of the table above; they are the LAST four rows of the table
   on both sides. ssb_checked and ssb_statistics chain into ssb_errors then ssb_rar as the oracle
   does (jal 0x4b0b0 then tail j 0x4b018). */

/*@* /proc/driver/onu/ssb_rar — anon@0x4b018 (152 B) */
void ssb_rar_dump(struct seq_file *s)
{
	uint32_t rar[9];

	ssb_rar_get(rar);
	seq_printf(s, "\nRAR overview\n\n");
	seq_printf(s, "         0        1        2        3        4        5        6        7        8\n");
	seq_printf(s, "RAR: %08X %08X %08X %08X %08X %08X %08X %08X %08X\n\n",
		   rar[0], rar[1], rar[2], rar[3], rar[4], rar[5], rar[6], rar[7], rar[8]);
}

/*@* /proc/driver/onu/ssb_errors — anon@0x4b0b0 (212 B): the five counters; the percentage is
    (not_checked * 100) / 18432, the oracle's mulhi 0x38e38e39 >> 12 */
void ssb_errors_dump(struct seq_file *s)
{
	int not_checked = ONU_GPE_LLT_MAX - ssb_checked_once;

	seq_printf(s, "\nSSB CHECK ERRORS\n\n");
	seq_printf(s, "    segments not yet checked:   %d (%d%%)\n", not_checked,
		   (not_checked * 100) / ONU_GPE_LLT_MAX);
	seq_printf(s, "    failed segments found:      %d\n", ssb_failed_segments);
	seq_printf(s, "    failed words found:         %d\n", ssb_failed_words);
	seq_printf(s, "    segments fixed - RAR:       %d\n", ssb_fixed_rar);
	seq_printf(s, "    segments fixed - hold:      %d\n", ssb_fixed_hold);
}

/*@* /proc/driver/onu/ssb_checked — anon@0x4b510 (400 B): the 1024-segment window around the last
    segment touched, only the entries whose check counter is nonzero */
void ssb_checked_dump(struct seq_file *s)
{
	uint16_t seg = (uint16_t)((ssb_last_segment >> 10) << 10);
	uint16_t end = (uint16_t)(((ssb_last_segment >> 10) + 1) << 10);

	seq_printf(s, "\nONLY CHECKED SSB SEGMENTS INFORMATION\n\n");
	if (end > ONU_GPE_LLT_MAX)	/*@ `sltiu $2,$19,0x4801` @0x4b568 */
		end = ONU_GPE_LLT_MAX;
	for (; seg < end; seg++) {
		uint32_t w = ssb_seg_status[seg];
		uint32_t cnt = w >> 18;
		uint32_t psa;
		const char *err, *st;

		if (cnt == 0)
			continue;
		psa = ssb_segment_psa(seg);
		err = (w & 0xffff) ? "-> with ERROR" : "";
		st = (w & (1u << 16)) ? " - hold" :
		     (w & (1u << 17)) ? " - repaired using RAR and released" : "";
		seq_printf(s, "seg. #%05d (0x%08X): checked %5dx: %s  %s\n", seg, psa, cnt, err, st);
	}
	ssb_errors_dump(s);
	ssb_rar_dump(s);
}

/*@* /proc/driver/onu/ssb_statistics — anon@0x4b6b0 (388 B): all 0x4800 entries, 16 per row */
void ssb_statistics_dump(struct seq_file *s)
{
	uint32_t seg;

	seq_printf(s, "\nALL SSB SEGMENTS CHECK INFORMATION\n\n");
	seq_printf(s, "            +000 +040 +080 +0C0 +100 +140 +180 +1C0 +200 +240 +280 +2C0 +300 +340 +380 +3C0 ");
	for (seg = 0; seg < ONU_GPE_LLT_MAX; seg++) {
		uint32_t w = ssb_seg_status[seg];

		if ((seg & 0xf) == 0) {
			seq_printf(s, "\n");
			seq_printf(s, "0x%08X  ", ssb_segment_psa(seg));
		}
		if (w & (1u << 16))
			seq_printf(s, "hold ");
		else if (w & (1u << 17))
			seq_printf(s, " RAR ");
		else
			seq_printf(s, "%4d ", w >> 18);
	}
	seq_printf(s, "\n");
	ssb_errors_dump(s);
	ssb_rar_dump(s);
}

extern int g_p;

void ssb_dump(struct seq_file *s)
{
	uint32_t i, k, psa;

	/*g_p = 1; */
	seq_printf(s, "link\n");
	seq_printf(s, "ctrl:  ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(ctrl, link_port[i]));
	}
	seq_printf(s, "\nirnen:   ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(irnen, link_port[i]));
	}
	seq_printf(s, "\nirnicr:  ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(irnicr, link_port[i]));
	}
	seq_printf(s, "\nirncr:   ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(irncr, link_port[i]));
	}
	seq_printf(s, "\nlen:     ");
	for (i = 0; i < 3; i++) {
		seq_printf(s, "%08x ", link_r32_table(len, link_port[i]));
	}
	seq_printf(s, "\nlsa table\n");
	for (i = 0; i < 128; i++) {
		psa =
		    ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
		    (i * ONU_GPE_BUFFER_SEGMENT_SIZE);
		seq_printf(s, "%08x:  ", psa);
		for (k = 0; k < 16 && i < 128; k++, i++) {
			psa =
			    ONU_SBS0RAM_BASE + ONU_RAM_PACKET_BUFFER_OFFSET +
			    (i * ONU_GPE_BUFFER_SEGMENT_SIZE);
			seq_printf(s, "%08x ", reg_r32((void *)psa));
		}
		seq_printf(s, "\n");
	}
}

#endif

/*@ #FAITHFUL-PORT (task #70): ssb_rar_get@0x606ac / ssb_rar_set@0x6021c — access the
 * 9 RAR (address-reduction) registers in the SBS0RED MMIO block (the onu_probe-mapped
 * `sbs0red` pointer, phys ONU_SBS0RED_BASE; one 32-bit register every 8 bytes). .ko-verified
 * against the 7.5.1 oracle: HI16/LO16 reloc `sbs0red` = the block base, re-loaded per register
 * (@0x606b4/0x606c0); onu_register_read/write per reg. #FAITHFUL-PORT(442): was a KSEG1 literal.
 * Each entry holds 17 bits of data (bits 0..16) plus a valid strobe (bit 17, 0x20000). */
int ssb_rar_get(uint32_t *out)
{
	unsigned int i;

	for (i = 0; i < 9; i++)
		out[i] = onu_register_read((uint8_t *)sbs0red + i * 8);	/*@ #FAITHFUL-PORT(442) */

	return 0;
}

int ssb_rar_set(const uint32_t *in)
{
	unsigned int i;

	for (i = 0; i < 9; i++) {
		void *reg = (uint8_t *)sbs0red + i * 8;	/*@ #FAITHFUL-PORT(442) */
		uint32_t r = onu_register_read(reg);

		if (in[i] != 0) {
			/* install the 17-bit data, preserve the upper bits */
			onu_register_write(reg, (r & 0xFFFE0000) | (in[i] & 0x0001FFFF));
			/* re-read, then set the valid strobe (bit 17) */
			r = onu_register_read(reg);
			onu_register_write(reg, r | 0x00020000);
		} else {
			/* clear the valid strobe only */
			onu_register_write(reg, r & 0xFFFDFFFF);
		}
	}

	return 0;
}
