/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#ifndef _drv_onu_ssb_h
#define _drv_onu_ssb_h

/** \addtogroup ONU_LL_REFERENCE GPON Low-level Functions
   @{
*/

/** \addtogroup ONU_LL_SSB Shared Segment Buffer Low-level Functions

   Low-level functions to control the Shared Segment Buffer (SSB).
   @{
*/

/** Aging command max size [bytes]*/
#define SSB_CMD_AGING_SIZE	48

#define SBB_SEG_GET(len_bytes)	\
	((len_bytes) ? ((len_bytes)-1)/ONU_GPE_BUFFER_SEGMENT_SIZE + 1 : 0)

/*@ #FAITHFUL-999zzzzo0 (#365): SEVEN arguments, not five. ORACLE ssb_iqueue_write
   @0x5fef0 (356 B) and ssb_equeue_write @0x5fca8 (312 B) both take
   (a0, a1, a2, a3=plen, ARG5=data, ARG6=hdr, ARG7=tag) — frame -0x40 / -0x48, so the
   caller's outgoing sp+0x10/0x14/0x18 are read at sp+0x50/0x54/0x58 (iqueue:
   0x5ff6c/0x5ff68/0x5ff74) and sp+0x58/0x5c/0x60 (equeue: 0x5fcc0/0x5fcb0/0x5fcb4).
   `hdr` is a {u32 len; u8 payload[]} prepend block; `tag` is a 32-bit 802.1Q word
   inserted at frame offset 12 (after DA+SA). Both are forwarded verbatim to
   ssb_data_write as its ARG5/ARG6. */
typedef int (*ssb_write_t) (const uint32_t qid, const uint32_t gem_port_index,
			    const uint32_t pdu_type,
			    const uint32_t plen, const uint8_t *data,
			    const uint32_t *hdr, const uint32_t tag);

/**
   Initialize the SSB block (ssb0).
*/
void ssb_init(void);

/*@*
   Write data to the SSB.

   \param max_len    Data length
   \param data       Data to write
   \param hlsa       Returned Head LSA
   \param tlsa       Returned Tail LSA
   \param hdr        Optional prepend block {u32 len; u8 payload[len]}, or NULL
   \param tag        Optional 802.1Q word inserted at frame offset 12, or 0

   \return on success the TOTAL number of bytes placed in the SSB, i.e.
	   max_len + (hdr ? hdr[0] : 0) + (tag ? 4 : 0); -1 on failure.
   #FAITHFUL-999zzzzo0 (#365): ORACLE @0x5fa60, 416 B. The success return is $22
   (0x5fba0 move $2,$22), built in four cases at 0x5fab0 / 0x5facc / 0x5fbcc /
   0x5fbb8+0x5facc. Our old version returned 0 and both callers then programmed
   `plen` into the SSB command — SHORT by hdr[0]+4 as soon as a tag is inserted.
*/
int ssb_data_write(const uint32_t max_len, const uint8_t *data,
		   uint32_t *hlsa, uint32_t *tlsa,
		   const uint32_t *hdr, const uint32_t tag);

/*@*
   Read the PDU information from the hardware Egress Queue.
   This information will be used to read the PDU data afterwards.

   The data read process is splitted into tow functions to allow the calling
   process to allocate the destination data memory.

   \param epn        Egress Port NUmber
   \param info       PDU information retrieved from queue
   for simple network access. Used for testing purposes
*/
int ssb_egress_info_read(const uint8_t epn, struct onu_pdu_info *info);

/**
   Convert the link data buffer

   \param data       Link data buffer
   \param info       PDU information retrieved from queue

*/
void link_info_read(const uint32_t *data, struct onu_pdu_info *info);

/**
   Execute a read request.

   \param idx        Link Interface Index

*/
void link_data_request(const uint8_t idx);

/**
   Read Link FIFO data.

   \param idx        Link Interface Index
   \param pos        Data buffer position
   \param max_size   Data buffer size (in 32 bit words)
   \param data       Data buffer

*/
int link_fifo_read(const uint8_t idx, uint32_t *pos, const uint32_t max_size, uint32_t *data);

/**
   Read the PDU data from the hardware.
   In case that the data pointer is zero the PDU will be freed.

   \param info       PDU information to be used
   \param data       PDU data retrieved from queue
*/
int ssb_ingress_data_read(const struct onu_pdu_info *info, uint8_t *data);

/**
   Read the PDU data from the hardware.
   In case that the data pointer is zero the PDU will be freed.

   \param info       PDU information to be used
   \param data       PDU data retrieved from queue
*/
int ssb_egress_data_read(const struct onu_pdu_info *info, uint8_t *data);

/** Write data to free segments

   \param qid            Queue ID
   \param gem_port_index GEM Port Index
   \param pdu_type       \ref GPE_PDU_TYPE_ETH for downstream or
		         \ref GPE_PDU_TYPE_OMCI for upstream direction
   \param plen            data length
   \param data           OMCI PDU or Ethernet frame (not padded, no fcs)

   \return
   - -2 inserting of segment failed
   - -1 out of memory, can not allocate free segment
   - 0 success
*/
int ssb_iqueue_write(const uint32_t qid, const uint32_t gem_port_index,
		     const uint32_t pdu_type,
		     const uint32_t plen, const uint8_t *data,
		     const uint32_t *hdr, const uint32_t tag);

/** Write SCE command to the ingress queue \ref ONU_GPE_INGRESS_QUEUE_CPU_DS

   \param lsa        LSA
   \param len        command length
   \param cmd        command data

   \return
   - -2 inserting of segment failed
   - -1 out of memory, can not allocate free segment
   - 0 success
*/
int ssb_cmd_write(const uint16_t lsa, const uint32_t len, const uint8_t *cmd);

int ssb_equeue_write(const uint32_t qid, const uint32_t gem_port_index,
		     const uint32_t pdu_type,
		     const uint32_t plen, const uint8_t *data,
		     const uint32_t *hdr, const uint32_t tag);

int ssb_equeue_read(const uint32_t qid, const uint32_t max_len,
		    uint8_t *data, uint32_t *len);

/**
   Read the 9 RAR (address-reduction) registers from the SBS0RED register block.
   \param out array of at least 9 uint32_t
   \return 0 on success
*/
int ssb_rar_get(uint32_t *out);

/**
   Program the 9 RAR registers in the SBS0RED block. Per entry: nonzero installs
   the 17-bit data and sets the valid strobe (bit 17); zero clears the strobe.
   \param in array of at least 9 uint32_t
   \return 0 on success
*/
int ssb_rar_set(const uint32_t *in);

/*@ ── the SBS0RAM segment march self-test (FIO_ONU_SSB_CHECK / CLI onusc), #FAITHFUL-999zzzzs2 (#376) */
struct ssb_test_record;

/**
   Test `seg_count' (8-bit) free segments with `pattern' (0 = the six-pattern sweep); the last
   `ring' results land in masks[]/addrs[]. Sleeps ~525 ms per segment, holds no lock.
   \return failed-segment count, or -1 when the free pool is empty
*/
int ssb_segm_test_range(uint32_t seg_count, const uint32_t pattern, uint32_t *masks,
			uint32_t *addrs, const uint32_t ring);

/** Print the 19 ERR-level lines describing one failed segment. */
void ssb_segm_tst_rslt_print(const struct ssb_test_record *rec);

/** One RAR word per nonzero nibble of the failed-word bitmap; `count' receives how many (<= 4). */
void get_slices_addresses(const struct ssb_test_record *rec, uint32_t *out, uint8_t *count);

#if defined(INCLUDE_DUMP)

/**
   Dump the SSB memory.
*/
void ssb_dump(struct seq_file *s);

/*@* the self-test's four /proc reporters (oracle dump-table rows +0x648..+0x684) */
void ssb_statistics_dump(struct seq_file *s);
void ssb_checked_dump(struct seq_file *s);
void ssb_errors_dump(struct seq_file *s);
void ssb_rar_dump(struct seq_file *s);

#endif

/*! @} */

/*! @} */

#endif
