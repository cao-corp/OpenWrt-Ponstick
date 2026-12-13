/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_onu_gpe_api.h
   Device Driver, GPON Packer Engine
*/
#ifndef _drv_onu_gpe_api_h
#define _drv_onu_gpe_api_h

#include "drv_onu_std_defs.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gpe_tables.h"
#include "drv_onu_types.h"

EXTERN_C_BEGIN
/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/
/** \defgroup ONU_GPE_INTERNAL Packet Engine - Internal

    This chapter describes the software interface to access and configure the
    GPON Packet Engine (GPE).

    @{
*/
extern const struct onu_entry gpe_function_table[];
extern const unsigned int gpe_function_table_size;

#ifndef SWIG
/** Firmware header size in bytes */
#define PE_FW_HEADER_SIZE		16

#define PE_FW_FLAG0_OFFSET_WORD		1
#define PE_FW_FLAG1_OFFSET_WORD		2
#define PE_FW_OPT_HDR_LEN_OFFSET_WORD	3

#define PE_FW_FLAG0_OPT_HEADER_MASK	0x80000000
#endif

enum onu_errorcode gpe_init(struct onu_device *p_dev,
			    const struct gpe_init_data *param);

enum onu_errorcode gpe_debug_init(struct onu_device *p_dev,
				  const struct gpe_init_data *param);

enum onu_errorcode
gpe_low_level_modules_enable(struct onu_device *p_dev,
			     const struct gpe_ll_mod_sel *param);

enum onu_errorcode gpe_cfg_set(struct onu_device *p_dev,
			       const struct gpe_cfg *param);
enum onu_errorcode gpe_cfg_get(struct onu_device *p_dev, struct gpe_cfg *param);

enum onu_errorcode gpe_status_get(struct onu_device *p_dev,
				  struct gpe_status *param);

#ifndef SWIG
enum onu_errorcode gpe_arbiter_get(struct onu_device *p_dev,
				   struct gpe_arbiter *param);
enum onu_errorcode gpe_arbiter_set(struct onu_device *p_dev,
				   const struct gpe_arbiter *param);
#endif

enum onu_errorcode gpe_gem_port_add(struct onu_device *p_dev,
				    const struct gpe_gem_port *in,
				    struct gpe_gem_port *out);
enum onu_errorcode gpe_gem_port_delete(struct onu_device *p_dev,
				       const struct gem_port_id *param);
enum onu_errorcode gpe_gem_port_get(struct onu_device *p_dev,
				    const struct gem_port_id *in,
				    struct gpe_gem_port *out);
enum onu_errorcode gpe_gem_port_set(struct onu_device *p_dev,
				    const struct gpe_gem_port *in);

enum onu_errorcode gpe_tcont_create(struct onu_device *p_dev,
				 const struct gpe_tcont_cfg *param);
enum onu_errorcode gpe_tcont_set(struct onu_device *p_dev,
				 const struct gpe_tcont *param);
enum onu_errorcode gpe_tcont_get(struct onu_device *p_dev,
				 const struct tcont_index *in,
				 struct gpe_tcont *out);
enum onu_errorcode gpe_tcont_delete(struct onu_device *p_dev,
				    const struct tcont_index *param);

enum onu_errorcode gpe_egress_port_create(struct onu_device *p_dev,
					  const struct gpe_eport_create *param);
enum onu_errorcode gpe_egress_port_get(struct onu_device *p_dev,
				       const struct gpe_epn *in,
				       struct gpe_eport_create *out);
enum onu_errorcode gpe_port_index_get(struct onu_device *p_dev,
				      const struct gpe_egress_port *in,
				      struct gpe_eport_create *out);
enum onu_errorcode gpe_egress_port_delete(struct onu_device *p_dev,
					  const struct gpe_egress_port *param);
enum onu_errorcode
gpe_egress_port_cfg_set(struct onu_device *p_dev,
			const struct gpe_egress_port_cfg *param);
enum onu_errorcode gpe_egress_port_cfg_get(struct onu_device *p_dev,
					   const struct gpe_epn *in,
					   struct gpe_egress_port_cfg *out);

enum onu_errorcode
gpe_egress_port_status_get(struct onu_device *p_dev,
			   const struct gpe_epn *in,
			   struct gpe_egress_port_status *param);

enum onu_errorcode
gpe_backpressure_cfg_set(struct onu_device *p_dev,
			 const struct gpe_backpressure_cfg *param);
enum onu_errorcode gpe_backpressure_cfg_get(struct onu_device *p_dev,
					    struct gpe_backpressure_cfg *param);

enum onu_errorcode
gpe_ingress_queue_cfg_set(struct onu_device *p_dev,
			  const struct gpe_iqueue_cfg *param);
enum onu_errorcode gpe_ingress_queue_cfg_get(struct onu_device *p_dev,
					    const struct gpe_iqueue *in,
					    struct gpe_iqueue_cfg *out);
enum onu_errorcode gpe_ingress_queue_status_get(struct onu_device *p_dev,
					    const struct gpe_iqueue *in,
					    struct gpe_iqueue_status *out);

enum onu_errorcode
gpe_egress_queue_create(struct onu_device *p_dev,
			const struct gpe_equeue_create *param);
enum onu_errorcode gpe_egress_queue_delete(struct onu_device *p_dev,
					    const struct gpe_equeue *param);
enum onu_errorcode gpe_egress_queue_get(struct onu_device *p_dev,
					const struct gpe_equeue *in,
					struct gpe_equeue_create *out);
enum onu_errorcode
gpe_egress_queue_cfg_set(struct onu_device *p_dev,
			 const struct gpe_equeue_cfg *param);
enum onu_errorcode gpe_egress_queue_cfg_get(struct onu_device *p_dev,
					    const struct gpe_equeue *in,
					    struct gpe_equeue_cfg *out);
enum onu_errorcode gpe_egress_queue_status_get(struct onu_device *p_dev,
					       const struct gpe_equeue *in,
					       struct gpe_equeue_status *out);
enum onu_errorcode gpe_egress_queue_path_get(struct onu_device *p_dev,
					     const struct gpe_equeue *in,
					     struct gpe_equeue_path *out);

enum onu_errorcode gpe_scheduler_create(struct onu_device *p_dev,
				        const struct gpe_sched_create *param);
enum onu_errorcode gpe_scheduler_delete(struct onu_device *p_dev,
				        const struct gpe_scheduler_idx *param);
enum onu_errorcode gpe_scheduler_get(struct onu_device *p_dev,
				     const struct gpe_scheduler_idx *in,
				     struct gpe_sched_create *out);
enum onu_errorcode gpe_scheduler_cfg_set(struct onu_device *p_dev,
					 const struct gpe_scheduler_cfg *param);
enum onu_errorcode gpe_scheduler_cfg_get(struct onu_device *p_dev,
					 const struct gpe_scheduler_idx *in,
					 struct gpe_scheduler_cfg *out);
enum onu_errorcode gpe_scheduler_status_get(struct onu_device *p_dev,
					    const struct gpe_scheduler_idx *in,
					    struct gpe_scheduler_status *out);

enum onu_errorcode
gpe_token_bucket_shaper_create(struct onu_device *p_dev,
			       const struct gpe_token_bucket_shaper *param);
enum onu_errorcode
gpe_token_bucket_shaper_delete(struct onu_device *p_dev,
			       const struct gpe_token_bucket_shaper *param);
enum onu_errorcode
gpe_token_bucket_shaper_get(struct onu_device *p_dev,
			    const struct gpe_token_bucket_shaper_idx *in,
			    struct gpe_token_bucket_shaper *out);
enum onu_errorcode
gpe_token_bucket_shaper_cfg_set(struct onu_device *p_dev,
			       const struct gpe_token_bucket_shaper_cfg *param);
enum onu_errorcode
gpe_token_bucket_shaper_cfg_get(struct onu_device *p_dev,
				const struct gpe_token_bucket_shaper_idx *in,
				struct gpe_token_bucket_shaper_cfg *out);
enum onu_errorcode
gpe_token_bucket_shaper_status_get(struct onu_device *p_dev,
				   const struct gpe_token_bucket_shaper_idx *in,
				   struct gpe_token_bucket_shaper_status *out);
/*@ #FAITHFUL-999zzzx1 (W133 §3.1) */
enum onu_errorcode gpe_shaper_create(struct onu_device *p_dev,
				     uint32_t tbs_scheduler_block_input,
				     uint32_t pir, uint32_t cir,
				     uint32_t pbs, uint32_t cbs,
				     uint16_t *out_index);

enum onu_errorcode gpe_meter_create(struct onu_device *p_dev,
				    struct gpe_meter *param);
enum onu_errorcode gpe_meter_delete(struct onu_device *p_dev,
				    const struct gpe_meter *param);
enum onu_errorcode gpe_meter_cfg_set(struct onu_device *p_dev,
				     const struct gpe_meter_cfg *param);
enum onu_errorcode gpe_meter_cfg_get(struct onu_device *p_dev,
				     const struct gpe_meter *in,
				     struct gpe_meter_cfg *out);
enum onu_errorcode gpe_meter_status_get(struct onu_device *p_dev,
				     const struct gpe_meter *in,
				     struct gpe_meter_status *out);


enum onu_errorcode
gpe_shared_buffer_cfg_set(struct onu_device *p_dev,
			  const struct gpe_shared_buffer_cfg *param);

enum onu_errorcode gpe_shared_buffer_cfg_get(struct onu_device *p_dev,
					     struct gpe_shared_buffer_cfg *out);

enum onu_errorcode
gpe_bridge_counter_get(struct onu_device *p_dev,
		       const struct gpe_bridge_cnt_interval *in,
		       struct gpe_bridge_counter *out);
enum onu_errorcode
gpe_bridge_port_counter_get(struct onu_device *p_dev,
		       const struct gpe_bridge_port_cnt_interval *in,
		       struct gpe_bridge_port_counter *out);
enum onu_errorcode
gpe_bridge_counter_threshold_set(struct onu_device *p_dev,
				 const struct gpe_cnt_bridge_threshold *param);
enum onu_errorcode
gpe_bridge_port_counter_threshold_set(struct onu_device *p_dev,
				 const struct gpe_cnt_bridge_port_threshold *param);
enum onu_errorcode
gpe_bridge_counter_threshold_get(struct onu_device *p_dev,
				 const struct gpe_bridge *in,
				 struct gpe_cnt_bridge_threshold *out);
enum onu_errorcode
gpe_bridge_port_counter_threshold_get(struct onu_device *p_dev,
				 const struct gpe_bridge_port_index *in,
				 struct gpe_cnt_bridge_port_threshold *out);
enum onu_errorcode
gpe_bridge_tca_get(struct onu_device *p_dev,
				      const struct gpe_bridge *in,
				      struct gpe_cnt_bridge_threshold *out);
enum onu_errorcode
gpe_bridge_port_tca_get(struct onu_device *p_dev,
				      const struct gpe_bridge_port_index *in,
				      struct gpe_cnt_bridge_port_threshold *out);
enum onu_errorcode
gpe_bridge_counter_reset(struct onu_device *p_dev,
			 const struct gpe_bridge_cnt_interval *param);
enum onu_errorcode
gpe_bridge_port_counter_reset(struct onu_device *p_dev,
			 const struct gpe_bridge_port_cnt_interval *param);

#ifndef SWIG
bool
gpe_bridge_port_valid(struct onu_control *ctrl,
			   const uint32_t index);

enum onu_errorcode sce_lan_cnt_get(struct onu_control *ctrl,
				   const uint8_t uni_idx,
				   struct sce_lan_counter *cnt);
#endif

enum onu_errorcode gpe_parser_cfg_set(struct onu_device *p_dev,
				      const struct gpe_parser_cfg *param);
enum onu_errorcode gpe_parser_cfg_get(struct onu_device *p_dev,
				      struct gpe_parser_cfg *out);

enum onu_errorcode
gpe_ethertype_filter_cfg_set(struct onu_device *p_dev,
			     const struct gpe_ethertype_filter_cfg *param);

enum onu_errorcode
gpe_ethertype_filter_cfg_get(struct onu_device *p_dev,
			     const struct gpe_ethertype_filter_index *in,
			     struct gpe_ethertype_filter_cfg *out);

enum onu_errorcode gpe_omci_send(struct onu_device *p_dev,
				 const struct gpe_omci_msg *param);

enum onu_errorcode gpe_tod_init(struct onu_device *p_dev,
				const struct gpe_tod_init_data *param);
enum onu_errorcode gpe_tod_sync_set(struct onu_device *p_dev,
				    const struct gpe_tod_sync *param);
enum onu_errorcode gpe_tod_get(struct onu_device *p_dev, struct gpe_tod *param);
enum onu_errorcode gpe_tod_sync_get(struct onu_device *p_dev,
				    struct gpe_tod_sync *param);

enum onu_errorcode
gpe_iqm_global_cfg_set(struct onu_device *p_dev,
		       const struct gpe_iqm_global_cfg *param);
enum onu_errorcode gpe_iqm_global_cfg_get(struct onu_device *p_dev,
					  struct gpe_iqm_global_cfg *param);

enum onu_errorcode
gpe_iqm_global_status_get(struct onu_device *p_dev,
			  struct gpe_iqm_global_status *param);

enum onu_errorcode gpe_tmu_global_cfg_get(struct onu_device *p_dev,
					  struct gpe_tmu_global_cfg *param);

enum onu_errorcode
gpe_tmu_global_status_get(struct onu_device *p_dev,
			  struct gpe_tmu_global_status *param);

enum onu_errorcode gpe_tmu_counter_get(struct onu_device *p_dev,
				       const struct gpe_cnt_tmu_sel *in,
				       struct gpe_cnt_tmu_val *out);

enum onu_errorcode gpe_sce_counter_get(struct onu_device *p_dev,
				       const struct gpe_cnt_sce_sel *in,
				       struct gpe_cnt_sce_val *out);

enum onu_errorcode gpe_gem_counter_get(struct onu_device *p_dev,
				       const struct gpe_gem_cnt_interval *in,
				       struct gpe_gem_counter *out);
enum onu_errorcode
gpe_gem_counter_threshold_set(struct onu_device *p_dev,
			      const struct gpe_cnt_gem_threshold *param);
enum onu_errorcode
gpe_gem_counter_threshold_get(struct onu_device *p_dev,
			      const struct gem_port_index *in,
			      struct gpe_cnt_gem_val *out);
enum onu_errorcode gpe_gem_tca_get(struct onu_device *p_dev,
				   const struct gem_port_index *in,
				   struct gpe_gem_tca_val *out);
enum onu_errorcode
gpe_gem_counter_reset(struct onu_device *p_dev,
		      const struct gpe_gem_cnt_interval *param);

#if defined(INCLUDE_SCE_DEBUG)
enum onu_errorcode sce_break_set(struct onu_device *p_dev,
				 const struct sce_break_point *param);
enum onu_errorcode sce_break_autocheck_enable(struct onu_device *p_dev,
					      const bool enable);
enum onu_errorcode sce_break_get(struct onu_device *p_dev,
				 const struct sce_break_index *in,
				 struct sce_break_point *out);
enum onu_errorcode sce_break_remove(struct onu_device *p_dev,
				    const struct sce_break_point *param);
enum onu_errorcode sce_break(struct onu_device *p_dev,
			     const struct sce_thread *in,
			     struct sce_break_info *out);
enum onu_errorcode sce_single_step(struct onu_device *p_dev,
				   const struct sce_thread *in,
				   struct sce_break_info *out);
enum onu_errorcode sce_run(struct onu_device *p_dev,
			   const struct sce_thread *param);
enum onu_errorcode sce_restart_vm(struct onu_device *p_dev,
				  const struct sce_restart_cfg *param);
enum onu_errorcode sce_run_mask(struct onu_device *p_dev,
				const struct sce_thread_mask *param);
enum onu_errorcode sce_break_mask(struct onu_device *p_dev,
				  const struct sce_thread_mask *param);
enum onu_errorcode sce_status_get(struct onu_device *p_dev,
				  struct sce_status *param);
enum onu_errorcode sce_reg_set(struct onu_device *p_dev,
			       const struct sce_register_val *param);
enum onu_errorcode sce_reg_get(struct onu_device *p_dev,
			       const struct sce_register *in,
			       struct sce_register_val *out);
enum onu_errorcode sce_mem_set(struct onu_device *p_dev,
			       const struct sce_memory_val *param);
enum onu_errorcode sce_mem_get(struct onu_device *p_dev,
			       const struct sce_memory *in,
			       struct sce_memory_val *out);
#ifndef SWIG
enum onu_errorcode sce_break_check(struct onu_device *p_dev,
				   struct sce_thread_mask *out);
#endif
#endif /* defined(INCLUDE_SCE_DEBUG)*/
enum onu_errorcode gpe_sce_download(struct onu_device *p_dev,
				    const struct sce_download_cfg *param);
#ifndef SWIG
enum onu_errorcode gpe_sce_selected_download(struct onu_device *p_dev,
					     const char *name,
					     const uint8_t num_pe);
#endif


enum onu_errorcode gpe_sce_version_get(struct onu_device *p_dev,
				       const struct sce_pe_index *in,
				       struct sce_version *out);

enum onu_errorcode
gpe_flat_egress_path_create(struct onu_device *p_dev,
			    const struct gpe_flat_egress_path *param);

/*@ #FAITHFUL-999zzzzt2: the argument arrives as a full 32-bit word (the ABI dispatcher passes io_buf by value,
   as stock does -- see drv_onu_abi751_tables.c); the oracle masks it to 16 bits itself
   (`andi $4,$5,0xffff' @0x25654), so the parameter is a u32 and the mask is explicit. */
enum onu_errorcode gpe_fsqm_check(struct onu_device *p_dev, uint32_t len_arg);

enum onu_errorcode gpe_cop_download(struct onu_device *p_dev,
				    const struct cop_download_cfg *param);

#ifndef SWIG
enum onu_errorcode gpe_iqueue_write_debug(struct onu_device *p_dev,
					  const struct ictrlc_write *param);

enum onu_errorcode onu_gpe_omci_handle(struct onu_control *ctrl);

int onu_gpe_egress_cpu_port_handle(struct onu_control *ctrl,
				   const uint32_t irnicr);
enum onu_errorcode gpe_gem_cnt_update(	struct onu_control *ctrl,
					const uint16_t index,
					const uint64_t reset_mask,
					const bool curr,
					void *p_data);
enum onu_errorcode gpe_bridge_cnt_update(struct onu_control *ctrl,
					 const uint16_t index,
					 const uint64_t reset_mask,
					 const bool curr,
					 void *p_data);
struct gpe_bridge_port_snapshot;	/*@ #FAITHFUL-DEVIATION(counter sweep once per tick): drv_onu_gpe_tables_api.h */
/*@ #FAITHFUL-DEVIATION(counter sweep once per tick): the periodic sweep's eight
   gpe_bridge_cnt_update calls from ONE read of the bridge-port table (W437, #425).
   *snap receives that read for the bridge-port loop (#438, W451). */
void gpe_bridge_cnt_update_all(struct onu_control *ctrl,
			       const uint64_t reset_mask,
			       const bool curr,
			       void *p_data,
			       struct gpe_bridge_port_snapshot *snap);
enum onu_errorcode gpe_bridge_port_cnt_update(struct onu_control *ctrl,
					 const uint16_t index,
					 const uint64_t reset_mask,
					 const bool curr,
					 void *p_data);
/*@ #FAITHFUL-DEVIATION(counter sweep once per tick) (#438, W451): gpe_bridge_port_cnt_update with the
   validity taken from the sweep's snapshot when that entry was read this tick; the periodic loop only. */
enum onu_errorcode gpe_bridge_port_cnt_update_snap(struct onu_control *ctrl,
					 const uint16_t index,
					 const uint64_t reset_mask,
					 const bool curr,
					 void *p_data,
					 const struct gpe_bridge_port_snapshot *snap);
int onu_cop_version_get(struct onu_control *ctrl,
			int cop_id,
			char *cop_name,
			int *major,
			int *minor);
#endif

enum onu_errorcode
gpe_lan_exception_cfg_set(struct onu_device *p_dev,
			  const struct gpe_lan_exception_cfg *param);
enum onu_errorcode
gpe_lan_exception_cfg_get(struct onu_device *p_dev,
			  const struct gpe_lan_exception_idx *in,
			  struct gpe_lan_exception_cfg *out);
enum onu_errorcode
gpe_ani_exception_cfg_set(struct onu_device *p_dev,
			  const struct gpe_ani_exception_cfg *param);
enum onu_errorcode
gpe_ani_exception_cfg_get(struct onu_device *p_dev,
			  const struct gpe_ani_exception_idx *in,
			  struct gpe_ani_exception_cfg *out);
enum onu_errorcode
gpe_exception_queue_cfg_set(struct onu_device *p_dev,
			    const struct gpe_exception_queue_cfg *param);
enum onu_errorcode
gpe_exception_queue_cfg_get(struct onu_device *p_dev,
			    const struct gpe_exception_queue_idx *in,
			    struct gpe_exception_queue_cfg *out);

#ifndef SWIG
enum onu_errorcode
gpe_tr181_counter_get(struct onu_device *p_dev,
		      const struct gpe_tr181_counters_cfg *in,
		      struct gpe_tr181_counters *out);
#endif


#ifndef SWIG
enum onu_errorcode gpe_device_capability_get(struct gpe_capability *cap);
/*@ #FAITHFUL-999zzzzt9: fills the 28-byte capability cache once (oracle onu_device_init @0x20378); onu_init fails on rc != 0. */
enum onu_errorcode gpe_capability_cache_init(void);
/*@ #FAITHFUL-PORT(438): the cached max_bridge_port word (oracle ctrl+0xF144), the bridge-port sweep bound. */
uint32_t gpe_capability_max_bridge_port_get(void);
#endif

enum onu_errorcode gpe_capability_get(struct onu_device *p_dev,
				      struct gpe_capability *param);

enum onu_errorcode
gpe_exception_profile_cfg_set(struct onu_device *p_dev,
			      const struct gpe_exception_profile_cfg *param);

enum onu_errorcode
gpe_exception_profile_cfg_get(struct onu_device *p_dev,
			      const struct gpe_exception_profile_idx *in,
			      struct gpe_exception_profile_cfg *out);

enum onu_errorcode gpe_egress_port_enable(struct onu_device *p_dev,
					  const struct gpe_epn *param);

enum onu_errorcode gpe_egress_port_disable(struct onu_device *p_dev,
					   const struct gpe_epn *param);

#ifndef SWIG
/**
   Enable the connected egress queues based on given egress port value.
   All connected scheduler will be evaluated for connected queues.

   \param ctrl    device control context
   \param epn     egress port
   \param ena     enable/disable
*/
void gpe_enqueue_enable(struct onu_control *ctrl, const uint32_t epn, const bool ena);

/**
   Flush all packets stored in the connected queues.
   The egress queues should be disabled first using gpe_enqueue_enable() .

   \param ctrl    device control context
   \param epn     egress port
*/
uint32_t gpe_enqueue_flush(struct onu_control *ctrl, const uint16_t epn);

enum onu_errorcode gpe_enqueue_modify(struct onu_control *ctrl, const uint16_t qid, const bool ena);

/*@*
   Apply the tail of the 7.5.1 lan_cfg_set: seed the per-port LED shadows with the
   oracle's power-on defaults and then raise the LAN "configured" capability flag
   (oracle ctrl+0xFDEC).

   #FAITHFUL-PORT (task #134, patch 890). In the oracle both writes are INLINE in
   lan_cfg_set@0x42b18 — the shadow fill inside its four-port loop (0x42c94-0x42d54)
   and the flag as the last store before the epilogue (0x42d6c). They live behind an
   accessor here only because the three objects they touch are FILE-STATICS in
   drv_onu_gpe.c (our standard treatment for divergent onu_control offsets, see the
   ctrl+0x1xxxx rule) while lan_cfg_set lives in drv_onu_lan.c. There is no oracle
   function of this name; ko_audit carries the resulting OURS-EXTRA-CALLEE on
   lan_cfg_set as a LEDGER entry with that verdict.

   ORDER MATTERS AND IS PRESERVED: defaults first, capability flag last. The flag is
   what un-gates the readers, so raising it before the shadows are seeded would expose
   an all-zero window.
*/
void lan_led_cfg_defaults_apply(void);
/*@ #FAITHFUL-999zzzzv7 (W374 D11): read / clear the same ctrl+0xFDEC shadow (lan_port_cfg_set @0x44890, lan_init @0x42a9c). */
bool lan_cfg_configured_get(void);
void lan_cfg_configured_clear(void);
#endif

/*@* Probe GPIO5 and latch whether PPS/LOS/NTR8K are usable (#223).
    Faithful to the tail of the oracle's onu_device_init @0x2053c-0x205c0; our
    onu_device_init merged into onu_init, which is why this needs a cross-TU entry
    point rather than living inline. MUST be called LATE in onu_init, matching the
    oracle's position immediately before its `return 0`. */
void onu_tod_pin_latch_probe(void);

/*@* Bring up the PSM (power-save-mode) FSM: seed the config words, init the lock and the
    wake-up event, and start the FSM thread. #FAITHFUL-PORT(999zzzzb3) of the oracle's
    `psm_init` @0x41644 (288 B).
    ⛔ CALL IT FROM THE ORACLE'S OWN POSITION, which is an init-ORDER observable
    (FINISH_PLAN §0 row 6) and therefore not free to move: the oracle's `onu_device_init`
    ordered callee list runs `… IFXOS_MutexInit, IFXOS_MutexInit, psm_init, gpio_request …`,
    so psm_init sits IMMEDIATELY BEFORE the GPIO5 stuck-pin probe — i.e. immediately before
    `onu_tod_pin_latch_probe()` in our merged onu_init.
    ⚠ `psm_exit` is deliberately absent: it has ZERO relocations of any kind in the oracle. */
int psm_init(struct onu_control *ctrl);

/*@* One PSM timer expiry: map the armed reason code through the oracle's 4-entry table
    (.rodata+0x1BE04 = {0x0000, 0x0100, 0x0200, 0x0080}) and post the resulting event.
    #FAITHFUL-PORT(999zzzzb3) of `psm_on_timer` @0x3fde0 (116 B).
    ⚠ NON-STATIC where the oracle's is FUNC LOCAL, for a FILE-LAYOUT reason only: the oracle
    calls it from `onu_timer_exec_PSM` in its own TU, and our `onu_timer_exec` is in
    drv_onu_common.c. Same divergence, same justification, as onu_tod_pin_latch_probe above.
    ⛔ RUNS IN SOFTIRQ — `onu_timer_deferred[ONU_TIMER_PSM]` is 0, the oracle's own dispatch
    mode for entry 7 — so nothing it reaches may sleep.
    Returns -1 on a reason code >= 4 (oracle @0x3fe08 `sltiu $2,$6,0x4`), else 0. */
enum onu_errorcode psm_on_timer(struct onu_control *ctrl);

/*@* Stop the PSM FSM thread: raise bShutDown, wake the event, join. OURS-ONLY — the oracle's
    `psm_exit` @0x41764 is an 8-byte no-op with ZERO relocations, and its `onu_exit` tears down
    only the worker and ToD threads.
    ⛔ MUST be called BEFORE `onu_timer_threads_stop()`: FSM handlers reach psm_timer_arm -> onu_timer_start
    -> hrtimer_start, and a live FSM after that function could re-arm into freed text (its cleared `live' flag
    now also no-ops a late re-arm — 999zzzzx0/#422; the order stays). Idempotent, safe if `psm_init` never ran. */
void psm_thread_stop(void);

/*@* Stop the ToD/NMEA thread and delete its event. #FAITHFUL-PORT of the oracle's OWN teardown,
    inlined in its `onu_exit` @.exit.text+0x240..+0x268; a function here only because the `tod_*`
    objects are file-statics in drv_onu_gpe.c.
    ⛔ CALL IT FROM THE ORACLE'S OWN POSITION — immediately after the per-instance
    `ploam_context_free` loop, i.e. between oracle callees 26 and 29. Init/exit ORDER is
    FINISH_PLAN §0 row 6. Idempotent, and safe when `gpe_tod_init` was never called. */
void tod_thread_stop(void);
/* no longer file-static — gtc_init (drv_onu_gtc.c) calls it, as the oracle does. */ /*@ #228 */
void onu_los_pin_update(const uint32_t val);
/*@ #FAITHFUL-999zzzzu5 (W335 §2): the oracle's anon@0x1e9b0 -- "is anything still asserting LOS?" -- TWO callers
   (onu_timer_exec_COUNTER's mode-0 arm and onu_gtc_ds_handle's), so it is a real, noinline function. */
int synce_los_pin_hold(void);

/*! @} */

/*! @} */

/*@ #B9-PROTO(999zzzzf3): prototypes for functions that GCC 15 -Wmissing-prototypes flagged
   and that CANNOT become static -- each is called from another translation unit (measured:
   1 to 7 non-comment references outside its defining .c). Declaring them is the correct fix
   for this half of B9; the 21 single-TU cases went static in 999zzzzf1 instead.
   ⚠ Signatures were extracted from the DEFINITIONS mechanically, not retyped, and this
   header is already #included by the defining .c (checked for all four headers) -- which is
   what makes the warning go away rather than merely adding a declaration somewhere.
   ⚠ The ORACLE binds these GLOBAL too (they are cross-TU there as well), so unlike the
   static conversions this changes no binding and no codegen -- it only tells the compiler
   what was already true. */
enum onu_errorcode lan_egress_discard_total(struct onu_control *ctrl, uint8_t uni, void *out8);
int gem_port_remove(const uint16_t gem_port_id);
int onu_pinctrl_drivers_register(void);
void onu_pinctrl_drivers_unregister(void);
void onu_synce_gtc_lof_handle(struct onu_control *ctrl);
void onu_rssi_synce_los_handle(const uint32_t los);
void onu_rssi_los_handle(const uint32_t los);
int gpe_dbg_channel_activate(struct onu_control *ctrl);
int gpe_dbg_channel_deactivate(struct onu_control *ctrl);

/*@ #FAITHFUL-999zzzzo1 (#365): the three pieces of state `net_pdu_write` reads to build
   the 802.1Q tag. In 7.5.1 all three are onu_control fields and need no linkage at all:
     · ctrl+0xFF11+uni*292 (u8 enable) and ctrl+0xFF12+uni*292 (u16 TCI) — the LCT VLAN,
       written by lan_port_lct_vlan_cfg_set @0x460dc (sb @0x4615c, sh @0x46194) and read
       by net_pdu_write @0x67d5c/0x67d68 and onu_gpe_egress_cpu_port_handle @0x68488.
     · ctrl+0x12FA8+uni (u8) — the per-instance VINAX-tag enable, written by
       gpe_vinax_tag_cfg_set @0x34248, read by net_pdu_write @0x67d7c.
     · ctrl+0x12FAC (u32, NOT indexed) — the VINAX tag word itself, written by
       gpe_sce_pe_init @0x3c978 (0x8100000a) and gpe_sce_constants_set @0x3c4fc, read by
       net_pdu_write @0x67d8c.
   Our onu_control does not carry the ctrl+0x1xxxx region, so these live as module state
   (the project's established pattern). They cross a translation-unit boundary here —
   producers in drv_onu_gpe.c / drv_onu_gpe_tables.c, consumer in drv_onu_lan.c — so they
   are declared rather than kept file-static, exactly as `onu_lport2pport` already is.
   ⚠ That is a deliberate exception to #B9-STATIC(999zzzzf1): there is no way to share an
   OBJECT across TUs without external linkage, and an accessor function would add an
   ours-only callee to a two-binary callee-set gate. Declaring them here (rather than
   re-typing an `extern` at the use site, which is what onu_lport2pport does) keeps ONE
   definition of the struct. */
struct onu_lct_vlan_cfg {
	uint8_t  enable;	/*@ oracle ctrl+0xFF11+lport*292 */
	uint16_t vlan;		/*@ oracle ctrl+0xFF12+lport*292, full 16 bits */
};
extern struct onu_lct_vlan_cfg lan_lct_vlan_cfg[4];
extern uint8_t  gpe_vinax_tag_shadow[4];	/*@ oracle ctrl+0x12FA8+instance */
extern uint32_t gpe_vinax_tag_word;		/*@ oracle ctrl+0x12FAC */

/*@ #FAITHFUL-DEVIATION(lan exception policer) -- TASKS #567, DEVIATIONS B45: applies the module's LAN exception policer
   policy to a LAN-port row about to be written (drv_onu_gpe.c; called by gpe_table_entry_intcmd's PE arm only). */
void gpe_lan_exc_policer_row(struct gpe_lan_port_table *row);

EXTERN_C_END
#endif
