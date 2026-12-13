/*@*****************************************************************************

  The shared-fibre load engine of mod_onu — ours, no 7.5.1 counterpart.

  #FAITHFUL-DEVIATION(pon shared load) — DEVIATIONS §B (the short upstream windows, the view, the downstream sweep, the
  counter compensation; B55 for the fold). What the whole fibre carries, measured below the GPE on the CPU0 island,
  published as RAW CUMULATIVE counters in /proc/driver/onu/pon_load (a reader differences two reads; the kernel computes no
  rate, keeps no ring, decides no class). Totals only: nothing per Port-ID, per Alloc-ID or per ONU is printed.

  The downstream SWEEP (off unless the owner switches it on: module parameter pon_load_sweep) briefly opens other homes'
  Port-IDs in the GTC's receive filter, one slice at a time, to count what the fibre carries for them; ICTRLG drops those
  frames (no valid GEM port) before anything else sees them. The hooks below keep every other user of the filter and of
  the three counters those frames reach exactly where it would be without the sweep:
    - a Port-ID WRITE (gtc_port_id_enable / _type_set / _encryption_set, gtc_ll_init's clear) restores open rows first;
    - a Port-ID READ (gtc_port_id_get / _is_active) sees the row without the nibbles the sweep opened;
    - a read of GEM_RXFCNT / GEM_RXBCNT / REASSERR returns the register minus onu_pon_load_bias (what the sweep let in,
      committed when a slice closes and never more than the counter moved meanwhile), after closing open rows first;
    - a software zeroing of GEM_RXFCNT or REASSERR zeroes that counter's bias with it.
  While the sweep has never run every flag is false and every bias 0: each hook is a test of one false flag (or a
  subtraction of 0), and every caller gets exactly what it got before.

******************************************************************************/
#ifndef _drv_onu_pon_load_h
#define _drv_onu_pon_load_h

struct seq_file;

/** gtc_frm_reset's read of GTC_FRM_RANGE, folded with every short window the engine cut out of the PSM period: returns
    the whole period's [MIN SSTART, MAX SSTOP] as if nothing else had reset the trackers (B55's envelope stays exact), or
    the hardware word itself when nothing valid was seen (0xFFFF0000 = no BW map). Called by the PSM thread only. */
uint32_t onu_pon_load_take_frm_period(uint32_t hw_word);

/** start / stop the engine: onu_init and onu_exit, on the island */
void onu_pon_load_init(void);
void onu_pon_load_exit(void);

/** /proc/driver/onu/pon_load */
void onu_pon_load_dump(struct seq_file *s);

/*@ ---- the sweep's hooks (#FAITHFUL-DEVIATION(pon shared load sweep) / (pon shared load compensation)) ---- */

/** what the sweep let in from other homes' Port-IDs, per counter, since that counter was last zeroed (modulo 2^32) */
struct onu_pon_load_bias {
	uint32_t frames;	/* GEM_RXFCNT */
	uint32_t bytes;		/* GEM_RXBCNT (no software writer: never zeroed) */
	uint32_t reasserr;	/* ICTRLG REASSERR */
};
extern struct onu_pon_load_bias onu_pon_load_bias;
/** the three counters as they were when the open slice started (before its first row write): what a reader is answered
    while rows are open */ /*@ W1437 part PL2 */
extern struct onu_pon_load_bias onu_pon_load_open_snap;

/** true while a slice holds rows of the Port-ID filter open */
extern bool onu_pon_load_rows_open;

/** the counter a software reset zeroes (onu_pon_load_before_counter_zero) */
enum { PON_LOAD_CNT_FRAMES, PON_LOAD_CNT_REASSERR };

void onu_pon_load_close_for_pid(void);
uint32_t onu_pon_load_rxpid_unmask(uint32_t group, uint32_t rd);
void onu_pon_load_before_counter_zero(unsigned int which);

/** before writing the Port-ID filter: open rows are restored first */
static inline void onu_pon_load_before_pid_write(void)
{
	if (unlikely(READ_ONCE(onu_pon_load_rows_open)))
		onu_pon_load_close_for_pid();
}

/** a Port-ID RAM row as read from RXPID_RD, without the nibbles an open slice added */
static inline uint32_t onu_pon_load_pid_read(const uint32_t group, const uint32_t rd)
{
	return unlikely(READ_ONCE(onu_pon_load_rows_open)) ? onu_pon_load_rxpid_unmask(group, rd) : rd;
}

/*@* GEM_RXFCNT / GEM_RXBCNT / REASSERR as a caller sees them, in any context (task, thread, interrupt): the register minus
    what the sweep let in (committed when a slice closes); while rows are open, the value the counter had when the slice
    started — nothing of the open slice in it, a little of our own traffic late (W1437 part PL2: a read no longer closes
    the slice). Monotonic: a close commits at most what the counter rose over the slice's bracket. */
static inline uint32_t onu_pon_load_comp(const uint32_t raw, const uint32_t *snap, const uint32_t *bias)
{
	return (unlikely(READ_ONCE(onu_pon_load_rows_open)) ? READ_ONCE(*snap) : raw) - READ_ONCE(*bias);
}
#define onu_pon_load_comp_frames(raw)	onu_pon_load_comp((raw), &onu_pon_load_open_snap.frames, &onu_pon_load_bias.frames)
#define onu_pon_load_comp_bytes(raw)	onu_pon_load_comp((raw), &onu_pon_load_open_snap.bytes, &onu_pon_load_bias.bytes)
#define onu_pon_load_comp_reasserr(raw)	\
	onu_pon_load_comp((raw), &onu_pon_load_open_snap.reasserr, &onu_pon_load_bias.reasserr)

#endif /* _drv_onu_pon_load_h */
