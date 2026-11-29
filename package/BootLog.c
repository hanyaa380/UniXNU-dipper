// SPDX-License-Identifier: MIT
// Diagnostic log on UFS (boot argument sheng-log=1): every 2 s the text the board page would show (the diagnostic page, the live
// banner, the GPU rows, a caught panic message) and the kernel message buffer are written to the last 32 MiB of userdata through
// NativeUfs's bounded log window, so a run can be read back afterwards (scripts/read-sheng-log.py over the Linux log reader).
//
// Window layout (4096-byte blocks): 0 header, 1..32 the kernel message buffer (oldest first), 33.. text slots of 8 blocks in a ring,
// then the export (version 3, int-150): the newest complete blob that user space handed over (boot_log_export_put: the Metal plugin's
// pipeline caches, so the next image can start with them) lies in NativeUfs's export region, the 256 MiB below the window, which the
// reader fetches on its own. Its two halves alternate, so the header always names a blob that is wholly on the medium. (Version 2 kept a
// 16 MiB area at the window's tail; the UI's pipeline caches outgrew it in int-148 and int-149.)
// The header is written last in each round, so a reader never trusts a slot or an export the header does not count yet.
#include <kern/thread.h>
#include <kern/clock.h>
#include <string.h>
#include <pexpert/pexpert.h>
#include <kern/misc_protos.h>
#include <IOKit/IOLib.h>

extern int native_ufs_log_open(uint64_t *, uint64_t *, const char **) __attribute__((weak_import));
extern int native_ufs_log_write(uint64_t, uint32_t, const void *) __attribute__((weak_import));
extern uint64_t native_ufs_export_blocks(void) __attribute__((weak_import));
extern int native_ufs_export_write(uint64_t, uint32_t, const void *) __attribute__((weak_import));
extern int native_ufs_log_sync(void) __attribute__((weak_import));
extern void native_ufs_panic_mode(void) __attribute__((weak_import));
extern unsigned native_ufs_store_gpt_check(void) __attribute__((weak_import));
extern uint32_t cs_text_fixup_parsed __attribute__((weak_import));
extern uint32_t cs_text_fixup_applied __attribute__((weak_import));
extern char boot_progress_page_text[48][120] __attribute__((weak_import));
extern char boot_progress_banner_text[49][120] __attribute__((weak_import));
extern volatile unsigned boot_progress_banner_rows __attribute__((weak_import));
extern char boot_progress_ext[8][48] __attribute__((weak_import));
extern char boot_progress_ext_wide[2][112] __attribute__((weak_import));
extern char boot_progress_panic_text[256] __attribute__((weak_import));
extern volatile uint32_t native_data_persist_state __attribute__((weak_import));
extern volatile uint32_t native_data_persist_header __attribute__((weak_import));
extern volatile uint32_t native_data_persist_gpt __attribute__((weak_import));
extern volatile uint32_t native_data_persist_gpt_after __attribute__((weak_import));
extern volatile uint64_t native_data_persist_pages __attribute__((weak_import));
extern volatile uint64_t native_data_persist_loaded __attribute__((weak_import));
extern volatile uint64_t native_data_persist_writes __attribute__((weak_import));
extern volatile uint64_t native_data_persist_syncs __attribute__((weak_import));
extern volatile uint64_t native_data_persist_errors __attribute__((weak_import));
extern volatile uint64_t native_data_persist_first_lba __attribute__((weak_import));
// NativeDwc3 USB device-mode probe (drivers/NativeDwc3): default-off register probe for the SSH-over-USB channel.
extern volatile uint32_t native_dwc3_stage __attribute__((weak_import));
extern volatile int32_t native_dwc3_status __attribute__((weak_import));
extern volatile uint32_t native_dwc3_mode __attribute__((weak_import));
extern volatile uint32_t native_dwc3_gsnpsid __attribute__((weak_import));
extern volatile uint32_t native_dwc3_gctl __attribute__((weak_import));
extern volatile uint32_t native_dwc3_dsts __attribute__((weak_import));
extern volatile uint32_t native_dwc3_dcfg __attribute__((weak_import));
extern volatile uint32_t native_dwc3_dalepena __attribute__((weak_import));
extern volatile uint32_t native_dwc3_prtcap __attribute__((weak_import));
extern volatile uint32_t native_dwc3_phy_ready __attribute__((weak_import));
extern volatile uint32_t native_dwc3_gcc_gdscr __attribute__((weak_import));
extern volatile int32_t native_dwc3_smmu_slot __attribute__((weak_import));
extern volatile int32_t native_dwc3_smmu_bank __attribute__((weak_import));
extern const char *volatile native_dwc3_failure __attribute__((weak_import));
extern const char *volatile native_dwc3_smmu_error __attribute__((weak_import));
extern volatile int native_gpu_addon_files __attribute__((weak_import));
extern volatile int native_gpu_addon_written __attribute__((weak_import));
extern volatile int native_gpu_addon_same __attribute__((weak_import));
extern volatile int native_gpu_addon_failed __attribute__((weak_import));
extern volatile int native_gpu_addon_error __attribute__((weak_import));
extern volatile int native_gpu_addon_stage __attribute__((weak_import));
extern volatile int native_gpu_addon_status __attribute__((weak_import));
extern volatile int native_gpu_addon2_stage __attribute__((weak_import));
extern volatile int native_gpu_addon2_status __attribute__((weak_import));
extern volatile int native_gpu_addon3_stage __attribute__((weak_import));
extern volatile int native_gpu_addon3_status __attribute__((weak_import));
extern volatile int native_gpu_addon4_stage __attribute__((weak_import));
extern volatile int native_gpu_addon4_status __attribute__((weak_import));
extern volatile uint64_t native_data_persist_present __attribute__((weak_import));
extern volatile int native_staged_apps_stage __attribute__((weak_import));
extern volatile int32_t native_buttons_stats[10] __attribute__((weak_import));
extern volatile int32_t native_backlight_stats[10] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_stage __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_status __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_votes __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_ahb __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_memnoc __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_snoc __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cx_gdscr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cx_hwctrl __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gx_gdscr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rcg_cmd __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rcg_cfg __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cxo __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cx_gmu __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gpll0_mode __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gpll0_l __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gpll0_user __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_sysreset __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_boot_config __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_init_result __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_cm3_cfg __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_hfi_status __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_counter_lo __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_counter_hi __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_boot_count __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_boot_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_boot_index __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_boot_old __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_boot_want __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_boot_got __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_scr0 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_sacr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_id0 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_id1 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_id2 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_id7 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_sgfsr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_sgfsynr0 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_num_smr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_num_cb __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_page_size __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_cb_base __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_used_cb __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_smr[16] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_s2cr[16] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_cbar[16] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_cba2r[16] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_cb_sctlr[16] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_cb_ttbr0_lo[16] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_cb_ttbr0_hi[16] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_cb_tcr[16] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_cb_mair0[16] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_cb_fsr[16] __attribute__((weak_import));
extern volatile uint64_t native_a630_gpu_smmu_gmu_root __attribute__((weak_import));
extern volatile uint64_t native_a630_gpu_smmu_gmu_block __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_pages __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_hole_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_smr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_s2cr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_cbar __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_sctlr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_tcr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_tcr2 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_mair0 __attribute__((weak_import));
extern volatile uint64_t native_a630_gpu_smmu_gmu_par __attribute__((weak_import));
extern volatile uint64_t native_a630_gpu_smmu_gmu_hole_par __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_restore_mask __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_restore_index __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_restore_old __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_restore_got __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_cbar_sticky __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_smmu_gmu_s2cr_sticky __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_tcm_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_tcm_reset __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_tcm_itcm_old[2] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_tcm_itcm_back[2] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_tcm_dtcm_old[2] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_tcm_dtcm_back[2] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rscc_status0 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rscc_seq_busy __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_pdc_tcs1_control __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_pdc_tcs1_enable __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_pdc_tcs1_wait __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_pdc_tcs3_control __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_pdc_tcs3_enable __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_pdc_tcs3_wait __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_pdc_enable __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_pdc_seq_start __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_pdc_seq_mem[5] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rsc_write_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rsc_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rsc_written __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rsc_old_enable __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rsc_final_enable __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_fw_bytes __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_fw_hash __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_fw_sum __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_fw_head[2] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_fw_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_fw_first_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_fw_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_fw_reset __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_init_mask __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_init_want __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_cp_resp __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_general7 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_started __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_hfi_started __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_hfi_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hfi_stage __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hfi_version __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hfi_last_msg __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hfi_last_seq __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hfi_last_error __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hfi_cmd_db_magic __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rail_gx_index __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rail_mx_index __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rail_oob __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rail_gx_gdscr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rail_gx_alias __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rail_power_state __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rail_sptprac __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rail_slumber __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_rail_gx_off __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_read_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_regs[11] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_write_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_write_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_write_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_prefix_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_prefix_written __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_prefix_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_prefix_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_prefix_index __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_prefix_old __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_prefix_want __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_prefix_got __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_written __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_index __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_old __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_want __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_got __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_mismatch_mask __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_core_rest_got_words[20] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hwcg_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hwcg_written __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hwcg_mismatches __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hwcg_mismatch_mask[4] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hwcg_verify_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hwcg_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hwcg_commit_mask __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hwcg_commit_got __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_hwcg_sptprac __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_written __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_first __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_mask[2] __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_verify_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_verify_index __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_verify_old __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_verify_want __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_protect_verify_got __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_g3d_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_g3d_pages __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_g3d_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_g3d_hole_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_g3d_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_g3d_sqe_size __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_g3d_sqe_hash __attribute__((weak_import));
extern volatile uint64_t native_a630_gpu_g3d_fb_phys __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_g3d_fb_size __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_write_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_wptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_rptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_status __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_int __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_smmu_fsr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_int_status __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_protect __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_status1 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cp_hw_fault __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_zap_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_zap_scm64 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_zap_supported __attribute__((weak_import));
extern volatile int32_t native_a630_gpu_zap_init_rc __attribute__((weak_import));
extern volatile int32_t native_a630_gpu_zap_setup_rc __attribute__((weak_import));
extern volatile int32_t native_a630_gpu_zap_auth_rc __attribute__((weak_import));
extern volatile int32_t native_a630_gpu_zap_shutdown_rc __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_zap_result __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_zap_seg_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_zap_trust_before __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_zap_trust_after __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_zap_wptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_zap_rptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cm4_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cm4_wptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cm4_rptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cm4_mem0 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_cm4_mem1 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_ib_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_ib_wptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_ib_rptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_ib_mem0 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_ib_mem1 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_wptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_rptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_value __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_timestamp __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_scratch __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_post0 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_post1 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_ib1_rem __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_base_cpi __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_depth_cpi __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_color_cpi __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_ib_cpi __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_cpi __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_fence_sqe_stat __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_wptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_rptr __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_fence __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_marker __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_pixel0 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_pixel1 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_pixel2 __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_cpi __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_sqe_stat __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_draw_unmap_ok __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_kmd_ready_state __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_kmd_mapped_state __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_kmd_buffer_count __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_kmd_buffer_bytes __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_kmd_submit_count __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_kmd_fence __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_kmd_fault __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_boot_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_rsc_boot_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_tcm_boot_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_smmu_boot_restore_bad __attribute__((weak_import));
extern volatile uint32_t native_a630_gpu_gmu_log[4] __attribute__((weak_import));
extern volatile int native_staged_apps_dirs __attribute__((weak_import));
extern volatile int native_staged_apps_files __attribute__((weak_import));
extern volatile int native_staged_apps_mib __attribute__((weak_import));
extern volatile int native_staged_apps_failed __attribute__((weak_import));
extern volatile int native_staged_apps_error __attribute__((weak_import));
extern char native_staged_apps_path[96] __attribute__((weak_import));
extern const char *boot_progress_tag(void) __attribute__((weak_import));
extern unsigned boot_ui_trace_role_rows(unsigned, char [][120], unsigned, unsigned) __attribute__((weak_import));
extern unsigned boot_ui_trace_hot_rows(char [][120], unsigned) __attribute__((weak_import));
extern unsigned long vm_kernel_slide;
extern volatile uint64_t native_gop_wait_stats[7] __attribute__((weak_import));
extern volatile uint32_t native_adreno_fence_wait[8] __attribute__((weak_import));
extern volatile uint64_t native_adreno_wait_outer[4] __attribute__((weak_import));
extern volatile uint32_t native_adreno_export_stats[4] __attribute__((weak_import));
extern volatile int32_t native_touch_strokes[16][7] __attribute__((weak_import));
extern volatile uint32_t native_touch_stroke_count __attribute__((weak_import));
extern volatile uint32_t native_wifi_stats[10] __attribute__((weak_import));
extern volatile uint32_t native_swipe_stats[6] __attribute__((weak_import));
extern volatile int32_t native_touch_extent[4] __attribute__((weak_import));
extern volatile uint32_t native_adreno_method_stats[20][4] __attribute__((weak_import));
extern volatile uint64_t native_adreno_vm_phase_us[2][8] __attribute__((weak_import));
extern volatile uint32_t native_adreno_map_fail[7][2] __attribute__((weak_import));
extern volatile uint32_t native_adreno_pool_stats[8] __attribute__((weak_import));
extern volatile uint32_t native_adreno_wc_audit[6] __attribute__((weak_import));
extern volatile uint32_t native_touch_edge_stats[4] __attribute__((weak_import));
// fajita touch bring-up (FajitaTouchProbe.cpp): the requested stage, its summary row and one row per stage plus the last I2C error.
extern volatile unsigned native_touch_stage_req __attribute__((weak_import));
extern char native_touch_rows[4][120] __attribute__((weak_import));
extern char fajita_touch_rows[10][120] __attribute__((weak_import));
extern volatile uint64_t native_adreno_reassert_ticks __attribute__((weak_import));
extern volatile uint64_t native_adreno_cache_stats[5] __attribute__((weak_import));
// NativeAdrenoPublish.cpp: per process name that opened the GPU, and the processes that asked the Metal discovery for its plugin.
struct native_adreno_client_record {char name[20]; uint32_t opens, refused, closes, slot, peak_mib, last_refusal;};
extern struct native_adreno_client_record native_adreno_client_log[8] __attribute__((weak_import));
struct native_adreno_client_text {char name[20]; char text[64];};
extern struct native_adreno_client_text native_adreno_client_text[4] __attribute__((weak_import));
extern volatile uint32_t native_adreno_mount_fail[4] __attribute__((weak_import));
extern volatile uint32_t native_adreno_window_overflow[4][3] __attribute__((weak_import));
struct native_adreno_asker_record {char name[20]; uint32_t reads;};
extern struct native_adreno_asker_record native_adreno_metal_askers[12] __attribute__((weak_import));
extern char native_gpu_coherence_row[120] __attribute__((weak_import));
extern size_t boot_progress_profile_rows(char *, size_t) __attribute__((weak_import));
extern size_t boot_progress_spawn_rows(char *, size_t) __attribute__((weak_import));
extern volatile uint64_t native_gpu_idle_sleeps __attribute__((weak_import));
extern volatile uint64_t native_gpu_idle_spins __attribute__((weak_import));
extern volatile uint32_t native_adreno_coherent_skips[4] __attribute__((weak_import));
extern volatile uint32_t native_adreno_io_coherent __attribute__((weak_import));
extern char native_cpufreq_row[120] __attribute__((weak_import));
// FajitaCpuFreq.cpp (fajita-cpufreq=<n>): summary, per-core MHz before the vote and latest, LUTs of d0, d1, L3.
extern char fajita_cpufreq_rows[6][256] __attribute__((weak_import));
// XNU (patches/xnu/fajita-pcpu.patch): the [sched] rows, refreshed by sched_pcpu_tick() from boot_log_tick.
extern char sched_pcpu_rows[2][240];
extern void sched_pcpu_tick(void);
extern uint32_t native_gpu_perf_vote[2] __attribute__((weak_import));
extern volatile uint32_t native_adreno_pool_status __attribute__((weak_import));
extern volatile uint32_t native_adreno_pool_wc __attribute__((weak_import));
extern volatile uint64_t native_adreno_fence_phys __attribute__((weak_import));
extern int (*native_adreno_dram_read32)(uint64_t, uint32_t *) __attribute__((weak_import));
extern int (*native_adreno_cached_read32)(uint64_t, uint32_t *) __attribute__((weak_import));
extern volatile uint32_t native_adreno_ring_log[4][4 + 112] __attribute__((weak_import));
extern volatile uint32_t native_adreno_ring_log_count __attribute__((weak_import));
extern volatile uint32_t native_adreno_ib_log[4][4 + 28] __attribute__((weak_import));
extern volatile uint32_t native_adreno_ib_log_count __attribute__((weak_import));
extern unsigned native_legacy_properties_now(char *, unsigned) __attribute__((weak_import));
extern unsigned native_legacy_clients_dump(char *, unsigned) __attribute__((weak_import));
extern unsigned native_legacy_swap_timeline(char *, unsigned) __attribute__((weak_import));
extern unsigned native_legacy_prepare_report(char *, unsigned) __attribute__((weak_import));
extern char native_adreno_metal_rows[48][96] __attribute__((weak_import));
extern unsigned native_legacy_state_words(char *, unsigned) __attribute__((weak_import));
extern volatile uint32_t native_adreno_view_diag[6] __attribute__((weak_import));
extern int boot_reset_probe(char *, unsigned) __attribute__((weak_import));
extern int boot_reset_bootloader(char *, unsigned) __attribute__((weak_import));
extern int boot_reset_mark_bootloader(char *, unsigned) __attribute__((weak_import));
extern int boot_reset_watchdog(uint32_t, char *, unsigned) __attribute__((weak_import));
extern volatile uint64_t native_adreno_import_diag[10] __attribute__((weak_import));
extern volatile uint32_t native_adreno_import_stage __attribute__((weak_import));
extern volatile uint64_t native_adreno_import_fail_pa __attribute__((weak_import)), native_adreno_import_fail_offset __attribute__((weak_import));
// What the reset probe and the autoreset attempt saw, for the [reset] section of the log.
static char boot_log_reset_probe_text[1024], boot_log_reset_result[120], boot_log_reset_mark[64], boot_log_reset_watchdog[120];
// The kernel message buffer (bsd/sys/msgbuf.h); only these leading fields are read.
struct boot_log_msgbuf {int msg_magic, msg_size, msg_bufx, msg_bufr; char *msg_bufc;};
extern struct boot_log_msgbuf *msgbufp;

enum {LogBlock = 4096, LogMsgFirst = 1, LogMsgBlocks = 32, LogSlotFirst = 33, LogSlotBlocks = 16, LogPeriodMs = 2000, LogMaxErrors = 3,
      LogExportStage = 64};   // export bytes staged per write: 256 KiB
struct boot_log_header {
  char magic[8];                 // "SHLOG001"
  uint32_t version, header_bytes;
  uint64_t boot_id;              // CNTPCT when the writer started: tells one run from the next
  uint64_t first_lba;            // absolute 4096-byte LBA of block 0 on LUN 0
  uint32_t window_blocks, msg_first, msg_blocks, msg_bytes, slot_first, slot_blocks, slot_count, slots_written;
  uint32_t uptime_s, rounds, write_errors, gpt_open, gpt_last, state;
  char tag[32];
  // version 3: the newest complete export at block export_first of the export region (export_blocks long, ending export_below blocks
  // below block 0 of this window); export_bytes 0 = nothing exported yet
  uint32_t export_first, export_blocks, export_bytes, export_generation;
  uint32_t export_below;
  // version 4: the diagnostic file export (BootDiagExport.c) at block diag_first of the export region, diag_bytes long (0 = none)
  uint32_t diag_first, diag_bytes;
};
// Writer state for the board page: 0 off, 1 waiting for the window, 2 writing, 3 stopped after errors, 4 stopped (GPT changed).
volatile uint32_t boot_log_state, boot_log_rounds, boot_log_errors;
volatile uint64_t boot_log_first_lba;
static int boot_log_started;
static struct boot_log_header *volatile boot_log_live;   // fajita: the writer's header, for boot_log_panic_flush
static uint32_t boot_log_slot_count;
static uint8_t *boot_log_buffer;   // LogMsgBlocks blocks: the message buffer, then reused for a slot and the header

// The export: boot_log_export_put takes the blob's pieces in order (any thread) and writes them through a staging buffer straight into
// the half of the export region that does not hold the last complete blob; once the last piece is on the medium that blob becomes the
// complete one, and the writer's next header names it. The lock serialises pieces and guards the counters.
static IOLock *export_lock;
static uint8_t *export_stage;
static uint32_t export_region;   // blocks of the export region, 0 = none
static uint32_t export_total, export_filled, export_generation, export_target, export_ready, export_ready_bytes, export_ready_first;
// The diagnostic file export takes the half the ready blob does not hold; from then on the plugin's exports are refused (-7), so neither
// overwrites the other. diag_status: 0 not asked, 1 running, 2 done, negative failed.
static uint32_t diag_first, diag_bytes;
static int diag_owned;
volatile int boot_diag_status;
extern volatile uint32_t boot_diag_files __attribute__((weak_import));
extern volatile uint32_t boot_diag_skipped __attribute__((weak_import));
extern volatile uint32_t boot_diag_errors __attribute__((weak_import));
extern uint64_t boot_diag_scan(uint64_t) __attribute__((weak_import));
extern int boot_diag_stream(int (*)(const void *, uint32_t, void *), void *) __attribute__((weak_import));
int boot_log_export_put(uint32_t generation, uint32_t total, uint32_t offset, const void *data, uint32_t size) {
  if (!export_lock || !generation || !total || !data || !size || offset > total || size > total - offset) return -1;
  IOLockLock(export_lock);
  int status = 0;
  const uint32_t half = export_region / 2, stage = LogExportStage * LogBlock;
  if (!half || !&native_ufs_export_write) status = -4;
  else if (total > (uint64_t)half * LogBlock) status = -5;
  else if (diag_owned) status = -7;
  if (!status && !export_stage) export_stage = (uint8_t *)IOMallocAligned(stage, LogBlock);
  if (!status && !export_stage) status = -2;
  if (!status && offset == 0) {
    export_generation = generation; export_total = total; export_filled = 0;
    export_target = export_ready && export_ready_first == 0 ? half : 0;
  }
  if (!status && (generation != export_generation || total != export_total || offset != export_filled)) status = -3;   // only in order
  const uint8_t *from = (const uint8_t *)data;
  while (!status && size) {
    const uint32_t at = export_filled % stage, n = size < stage - at ? size : stage - at;
    memcpy(export_stage + at, from, n);
    export_filled += n; from += n; size -= n;
    const int full = at + n == stage, done = export_filled == export_total;
    if (full || done) {
      const uint32_t used = at + n, blocks = (used + LogBlock - 1) / LogBlock;
      if (used % LogBlock) memset(export_stage + used, 0, blocks * LogBlock - used);
      if (!native_ufs_export_write(export_target + (export_filled - used) / LogBlock, blocks, export_stage)) {
        status = -6; export_generation = 0;   // the next generation starts over
      }
    }
    if (!status && done) {export_ready = export_generation; export_ready_bytes = export_total; export_ready_first = export_target;}
  }
  IOLockUnlock(export_lock);
  return status;
}

// The diagnostic export's writer: the same staging as boot_log_export_put, into its own half.
struct diag_sink {uint8_t *stage; uint32_t target, filled;};
static int diag_flush(struct diag_sink *k) {
  const uint32_t stage = LogExportStage * LogBlock, used = k->filled % stage ? k->filled % stage : stage;
  const uint32_t blocks = (used + LogBlock - 1) / LogBlock;
  if (used % LogBlock) memset(k->stage + used, 0, blocks * LogBlock - used);
  return native_ufs_export_write(k->target + (k->filled - used) / LogBlock, blocks, k->stage) ? 0 : -6;
}
static int diag_emit(const void *data, uint32_t size, void *arg) {
  struct diag_sink *k = arg;
  const uint32_t stage = LogExportStage * LogBlock;
  const uint8_t *from = data;
  while (size) {
    const uint32_t at = k->filled % stage, n = size < stage - at ? size : stage - at;
    memcpy(k->stage + at, from, n);
    k->filled += n; from += n; size -= n;
    if (at + n == stage && diag_flush(k)) return -6;
  }
  return 0;
}
static void diag_thread(void *arg, wait_result_t wait) {
  (void)arg; (void)wait;
  IOLockLock(export_lock);
  const uint32_t half = export_region / 2;
  struct diag_sink k = {NULL, export_ready && export_ready_first == 0 ? half : 0, 0};
  diag_owned = half != 0;
  IOLockUnlock(export_lock);
  int status = -4;
  if (half && &native_ufs_export_write && (k.stage = (uint8_t *)IOMallocAligned(LogExportStage * LogBlock, LogBlock))) {
    const uint64_t stream = boot_diag_scan((uint64_t)half * LogBlock - 16);
    const uint32_t head[4] = {0, 0, (uint32_t)stream, 0};
    if (!stream) status = -8;
    else {
      status = diag_emit("SHEXR001", 8, &k);
      if (!status) status = diag_emit(&head[2], 8, &k);
      if (!status) status = boot_diag_stream(diag_emit, &k);
      if (!status && k.filled % (LogExportStage * LogBlock)) status = diag_flush(&k);
      if (!status && k.filled != stream + 16) status = -9;
    }
    IOFreeAligned(k.stage, LogExportStage * LogBlock);
  }
  IOLockLock(export_lock);
  if (!status) {diag_first = k.target; diag_bytes = k.filled;}
  IOLockUnlock(export_lock);
  boot_diag_status = status ? status : 2;
}

static uint64_t log_ticks(void) {uint64_t v; __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(v)); return v;}

// Appends a text row without its trailing blanks; returns the new length (never past cap - 1).
static size_t put(char *out, size_t at, size_t cap, const char *text, size_t max) {
  size_t n = strnlen(text, max);
  while (n && (text[n - 1] == ' ' || text[n - 1] == 0)) --n;
  for (size_t i = 0; i < n && at + 2 < cap; ++i) {char c = text[i]; out[at++] = (c >= 32 && c < 127) ? c : '?';}
  if (at + 1 < cap) out[at++] = '\n';
  return at;
}

static size_t compose(char *out, size_t cap, uint32_t slot, unsigned now) {
  size_t at = 0;
  char head[96];
  snprintf(head, sizeof head, "#slot %u t=%us tag=%s", slot, now, &boot_progress_tag ? boot_progress_tag() : "");
  at = put(out, at, cap, head, sizeof head);
  if (&boot_progress_page_text) {
    at = put(out, at, cap, "[page]", 8);
    for (unsigned i = 0; i < 48; ++i) if (boot_progress_page_text[i][0]) at = put(out, at, cap, boot_progress_page_text[i], 120);
  }
  if (&boot_progress_banner_text && &boot_progress_banner_rows) {
    unsigned rows = boot_progress_banner_rows; if (rows > 49) rows = 49;
    at = put(out, at, cap, "[banner]", 10);
    for (unsigned i = 0; i < rows; ++i) at = put(out, at, cap, boot_progress_banner_text[i], 120);
  }
  if (&boot_progress_ext) {
    at = put(out, at, cap, "[ext]", 8);
    for (unsigned i = 0; i < 8; ++i) {char row[56]; snprintf(row, sizeof row, "X%u %.47s", i, boot_progress_ext[i]); at = put(out, at, cap, row, sizeof row);}
  }
  // The Data store's counters (NativeRamBlock), a row of their own: the ext slots they once shared are taken by other kits.
  if (&native_data_persist_state && native_data_persist_state) {
    char row[160];
    snprintf(row, sizeof row, "D st=%u hdr=%u gpt=%x/%x lba=%llx pres=%llu ld=%llu wr=%llu cm=%llu er=%llu pages=%llu", native_data_persist_state,
             native_data_persist_header, native_data_persist_gpt, native_data_persist_gpt_after, (unsigned long long)native_data_persist_first_lba,
             (unsigned long long)native_data_persist_present, (unsigned long long)native_data_persist_loaded, (unsigned long long)native_data_persist_writes,
             (unsigned long long)native_data_persist_syncs, (unsigned long long)native_data_persist_errors, (unsigned long long)native_data_persist_pages);
    at = put(out, at, cap, "[data]", 8);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_gpll0_mode && native_a630_gpu_stage >= 7) {
    char row[240];
    snprintf(row, sizeof row, "[a630g] gpll=%08x l=%08x user=%08x sys=%08x boot=%08x "
             "init=%08x cm3=%08x hfi=%08x cnt=%08x/%08x",
             native_a630_gpu_gpll0_mode, native_a630_gpu_gpll0_l,
             native_a630_gpu_gpll0_user, native_a630_gpu_gmu_sysreset,
             native_a630_gpu_gmu_boot_config, native_a630_gpu_gmu_init_result,
             native_a630_gpu_gmu_cm3_cfg, native_a630_gpu_gmu_hfi_status,
             native_a630_gpu_gmu_counter_lo, native_a630_gpu_gmu_counter_hi);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_gmu_boot_count && native_a630_gpu_stage >= 9) {
    char row[220];
    snprintf(row, sizeof row, "[a630b] wrote=%u bad=%u restore=%u idx=%u old=%08x want=%08x got=%08x",
             native_a630_gpu_gmu_boot_count, native_a630_gpu_gmu_boot_bad,
             native_a630_gpu_gmu_restore_bad, native_a630_gpu_gmu_boot_index,
             native_a630_gpu_gmu_boot_old, native_a630_gpu_gmu_boot_want,
             native_a630_gpu_gmu_boot_got);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_smmu_scr0 && native_a630_gpu_stage >= 11) {
    char row[220];
    snprintf(row, sizeof row, "[a630s] scr0=%08x sacr=%08x id0=%08x id1=%08x id2=%08x "
             "id7=%08x fsr=%08x syn=%08x smr=%u cb=%u used=%u page=%x base=%x",
             native_a630_gpu_smmu_scr0, native_a630_gpu_smmu_sacr,
             native_a630_gpu_smmu_id0, native_a630_gpu_smmu_id1,
             native_a630_gpu_smmu_id2, native_a630_gpu_smmu_id7,
             native_a630_gpu_smmu_sgfsr, native_a630_gpu_smmu_sgfsynr0,
             native_a630_gpu_smmu_num_smr, native_a630_gpu_smmu_num_cb,
             native_a630_gpu_smmu_used_cb, native_a630_gpu_smmu_page_size,
             native_a630_gpu_smmu_cb_base);
    at = put(out, at, cap, row, sizeof row);
    for (unsigned i = 0; i < native_a630_gpu_smmu_num_smr && i < 16; ++i) {
      snprintf(row, sizeof row, "[a630r%u] smr=%08x s2cr=%08x", i,
               native_a630_gpu_smmu_smr[i], native_a630_gpu_smmu_s2cr[i]);
      at = put(out, at, cap, row, sizeof row);
    }
    for (unsigned i = 0; i < native_a630_gpu_smmu_num_cb && i < 16; ++i) {
      snprintf(row, sizeof row, "[a630c%u] cbar=%08x cba2r=%08x sctlr=%08x "
               "ttbr0=%08x/%08x tcr=%08x mair0=%08x fsr=%08x", i,
               native_a630_gpu_smmu_cbar[i], native_a630_gpu_smmu_cba2r[i],
               native_a630_gpu_smmu_cb_sctlr[i],
               native_a630_gpu_smmu_cb_ttbr0_hi[i],
               native_a630_gpu_smmu_cb_ttbr0_lo[i],
               native_a630_gpu_smmu_cb_tcr[i],
               native_a630_gpu_smmu_cb_mair0[i],
               native_a630_gpu_smmu_cb_fsr[i]);
      at = put(out, at, cap, row, sizeof row);
    }
  }
  if (&native_a630_gpu_smmu_gmu_root && native_a630_gpu_stage >= 13) {
    char row[300];
    snprintf(row, sizeof row, "[a630u] root=%llx block=%llx pages=%u bad=%u holes=%u "
             "smr=%08x s2cr=%08x cbar=%08x sctlr=%08x tcr=%08x tcr2=%08x "
             "mair=%08x par=%llx holepar=%llx restore=%u",
             (unsigned long long)native_a630_gpu_smmu_gmu_root,
             (unsigned long long)native_a630_gpu_smmu_gmu_block,
             native_a630_gpu_smmu_gmu_pages, native_a630_gpu_smmu_gmu_bad,
             native_a630_gpu_smmu_gmu_hole_bad, native_a630_gpu_smmu_gmu_smr,
             native_a630_gpu_smmu_gmu_s2cr, native_a630_gpu_smmu_gmu_cbar,
             native_a630_gpu_smmu_gmu_sctlr, native_a630_gpu_smmu_gmu_tcr,
             native_a630_gpu_smmu_gmu_tcr2, native_a630_gpu_smmu_gmu_mair0,
             (unsigned long long)native_a630_gpu_smmu_gmu_par,
             (unsigned long long)native_a630_gpu_smmu_gmu_hole_par,
             native_a630_gpu_smmu_gmu_restore_bad);
    at = put(out, at, cap, row, sizeof row);
    snprintf(row, sizeof row, "[a630v] mask=%04x idx=%u old=%08x got=%08x "
             "sticky_s2cr=%08x sticky_cbar=%08x",
             native_a630_gpu_smmu_gmu_restore_mask,
             native_a630_gpu_smmu_gmu_restore_index,
             native_a630_gpu_smmu_gmu_restore_old,
             native_a630_gpu_smmu_gmu_restore_got,
             native_a630_gpu_smmu_gmu_s2cr_sticky,
             native_a630_gpu_smmu_gmu_cbar_sticky);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_gmu_tcm_bad && native_a630_gpu_stage >= 15) {
    char row[220];
    snprintf(row, sizeof row, "[a630t] reset=%u bad=%u "
             "itcm=%08x/%08x->%08x/%08x dtcm=%08x/%08x->%08x/%08x",
             native_a630_gpu_gmu_tcm_reset, native_a630_gpu_gmu_tcm_bad,
             native_a630_gpu_gmu_tcm_itcm_old[0],
             native_a630_gpu_gmu_tcm_itcm_old[1],
             native_a630_gpu_gmu_tcm_itcm_back[0],
             native_a630_gpu_gmu_tcm_itcm_back[1],
             native_a630_gpu_gmu_tcm_dtcm_old[0],
             native_a630_gpu_gmu_tcm_dtcm_old[1],
             native_a630_gpu_gmu_tcm_dtcm_back[0],
             native_a630_gpu_gmu_tcm_dtcm_back[1]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_rscc_status0 && native_a630_gpu_stage >= 16) {
    char row[220];
    snprintf(row, sizeof row, "[a630p] rscc=%08x/%08x tcs1=%x/%x/%x tcs3=%x/%x/%x enable=%08x start=%x",
             native_a630_gpu_rscc_status0, native_a630_gpu_rscc_seq_busy,
             native_a630_gpu_pdc_tcs1_control, native_a630_gpu_pdc_tcs1_enable,
             native_a630_gpu_pdc_tcs1_wait, native_a630_gpu_pdc_tcs3_control,
             native_a630_gpu_pdc_tcs3_enable, native_a630_gpu_pdc_tcs3_wait,
             native_a630_gpu_pdc_enable, native_a630_gpu_pdc_seq_start);
    at = put(out, at, cap, row, sizeof row);
    snprintf(row, sizeof row, "[a630q] seq=%08x/%08x/%08x/%08x/%08x",
             native_a630_gpu_pdc_seq_mem[0], native_a630_gpu_pdc_seq_mem[1],
             native_a630_gpu_pdc_seq_mem[2], native_a630_gpu_pdc_seq_mem[3],
             native_a630_gpu_pdc_seq_mem[4]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_rsc_written && native_a630_gpu_stage >= 17) {
    char row[180];
    snprintf(row, sizeof row, "[a630z] wrote=%u bad=%u restore=%u enable=%08x/%08x",
             native_a630_gpu_rsc_written, native_a630_gpu_rsc_write_bad,
             native_a630_gpu_rsc_restore_bad, native_a630_gpu_rsc_old_enable,
             native_a630_gpu_rsc_final_enable);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_gmu_fw_bytes && native_a630_gpu_stage >= 19) {
    char row[180];
    snprintf(row, sizeof row, "[a630w] bytes=%u hash=%08x sum=%08x head=%08x/%08x "
             "bad=%u first=%u restore=%u reset=%u",
             native_a630_gpu_gmu_fw_bytes, native_a630_gpu_gmu_fw_hash,
             native_a630_gpu_gmu_fw_sum, native_a630_gpu_gmu_fw_head[0],
             native_a630_gpu_gmu_fw_head[1], native_a630_gpu_gmu_fw_bad,
             native_a630_gpu_gmu_fw_first_bad,
             native_a630_gpu_gmu_fw_restore_bad,
             native_a630_gpu_gmu_fw_reset);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_gmu_init_want && native_a630_gpu_stage >= 20) {
    char row[240];
    snprintf(row, sizeof row, "[a630i] init=%08x want=%08x/%08x cp=%08x g7=%08x "
             "started=%u hfi_start=%u reset=%u hfi=%08x",
             native_a630_gpu_gmu_init_result, native_a630_gpu_gmu_init_want,
             native_a630_gpu_gmu_init_mask, native_a630_gpu_gmu_cp_resp,
             native_a630_gpu_gmu_general7, native_a630_gpu_gmu_started,
             native_a630_gpu_gmu_hfi_started, native_a630_gpu_gmu_sysreset,
             native_a630_gpu_gmu_hfi_status);
    at = put(out, at, cap, row, sizeof row);
    snprintf(row, sizeof row, "[a630j] boot=%u tcm=%u rsc=%u smmu=%u hfi=%u "
             "log=%08x/%08x/%08x/%08x",
             native_a630_gpu_gmu_boot_restore_bad,
             native_a630_gpu_gmu_tcm_boot_restore_bad,
             native_a630_gpu_gmu_rsc_boot_restore_bad,
             native_a630_gpu_gmu_smmu_boot_restore_bad,
             native_a630_gpu_gmu_hfi_restore_bad,
             native_a630_gpu_gmu_log[0], native_a630_gpu_gmu_log[1],
             native_a630_gpu_gmu_log[2], native_a630_gpu_gmu_log[3]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_hfi_stage && native_a630_gpu_stage >= 22) {
    char row[180];
    snprintf(row, sizeof row, "[a630k] handshake=%u ver=%08x msg=%u seq=%u "
             "err=%u db=%08x",
             native_a630_gpu_hfi_stage, native_a630_gpu_hfi_version,
             native_a630_gpu_hfi_last_msg, native_a630_gpu_hfi_last_seq,
             native_a630_gpu_hfi_last_error,
             native_a630_gpu_hfi_cmd_db_magic);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_rail_gx_index && native_a630_gpu_stage >= 23) {
    char row[220];
    snprintf(row, sizeof row, "[a630l] gx=%u mx=%u ack=%08x gdscr=%08x "
             "alias=%08x sptp=%08x power=%02x slumber=%u off=%u",
             native_a630_gpu_rail_gx_index,
             native_a630_gpu_rail_mx_index, native_a630_gpu_rail_oob,
             native_a630_gpu_rail_gx_gdscr,
             native_a630_gpu_rail_gx_alias,
             native_a630_gpu_rail_sptprac,
             native_a630_gpu_rail_power_state,
             native_a630_gpu_rail_slumber,
             native_a630_gpu_rail_gx_off);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_core_read_ok && native_a630_gpu_stage >= 24) {
    char row[220];
    snprintf(row, sizeof row, "[a630n] ok=%u rb=%08x r3=%08x int=%08x "
             "reset=%08x trust=%08x clock=%08x",
             native_a630_gpu_core_read_ok,
             native_a630_gpu_core_regs[0],
             native_a630_gpu_core_regs[1],
             native_a630_gpu_core_regs[2],
             native_a630_gpu_core_regs[3],
             native_a630_gpu_core_regs[4],
             native_a630_gpu_core_regs[5]);
    at = put(out, at, cap, row, sizeof row);
    snprintf(row, sizeof row, "[a630o] perf=%08x sqe=%08x rptr=%08x "
             "wptr=%08x chicken=%08x",
             native_a630_gpu_core_regs[6],
             native_a630_gpu_core_regs[7],
             native_a630_gpu_core_regs[8],
             native_a630_gpu_core_regs[9],
             native_a630_gpu_core_regs[10]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_core_write_ok && native_a630_gpu_stage >= 25) {
    char row[140];
    snprintf(row, sizeof row, "[a630x] ok=%u bad=%u restore=%u",
             native_a630_gpu_core_write_ok,
             native_a630_gpu_core_write_bad,
             native_a630_gpu_core_write_restore_bad);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_core_prefix_ok && native_a630_gpu_stage >= 26) {
    char row[220];
    snprintf(row, sizeof row, "[a630y] ok=%u wrote=%u bad=%u restore=%u "
             "idx=%u old=%08x want=%08x got=%08x",
             native_a630_gpu_core_prefix_ok,
             native_a630_gpu_core_prefix_written,
             native_a630_gpu_core_prefix_bad,
             native_a630_gpu_core_prefix_restore_bad,
             native_a630_gpu_core_prefix_index,
             native_a630_gpu_core_prefix_old,
             native_a630_gpu_core_prefix_want,
             native_a630_gpu_core_prefix_got);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_core_rest_ok && native_a630_gpu_stage >= 27) {
    char row[220];
    snprintf(row, sizeof row, "[a630y2] ok=%u wrote=%u bad=%u restore=%u "
             "mask=%05x idx=%u old=%08x want=%08x got=%08x",
             native_a630_gpu_core_rest_ok,
             native_a630_gpu_core_rest_written,
             native_a630_gpu_core_rest_bad,
             native_a630_gpu_core_rest_restore_bad,
             native_a630_gpu_core_rest_mismatch_mask,
             native_a630_gpu_core_rest_index,
             native_a630_gpu_core_rest_old,
             native_a630_gpu_core_rest_want,
             native_a630_gpu_core_rest_got);
    at = put(out, at, cap, row, sizeof row);
    snprintf(row, sizeof row, "[a630y3] g0..g9=%08x/%08x/%08x/%08x/%08x/"
             "%08x/%08x/%08x/%08x/%08x",
             native_a630_gpu_core_rest_got_words[0],
             native_a630_gpu_core_rest_got_words[1],
             native_a630_gpu_core_rest_got_words[2],
             native_a630_gpu_core_rest_got_words[3],
             native_a630_gpu_core_rest_got_words[4],
             native_a630_gpu_core_rest_got_words[5],
             native_a630_gpu_core_rest_got_words[6],
             native_a630_gpu_core_rest_got_words[7],
             native_a630_gpu_core_rest_got_words[8],
             native_a630_gpu_core_rest_got_words[9]);
    at = put(out, at, cap, row, sizeof row);
    snprintf(row, sizeof row, "[a630y4] g10..g19=%08x/%08x/%08x/%08x/%08x/"
             "%08x/%08x/%08x/%08x/%08x",
             native_a630_gpu_core_rest_got_words[10],
             native_a630_gpu_core_rest_got_words[11],
             native_a630_gpu_core_rest_got_words[12],
             native_a630_gpu_core_rest_got_words[13],
             native_a630_gpu_core_rest_got_words[14],
             native_a630_gpu_core_rest_got_words[15],
             native_a630_gpu_core_rest_got_words[16],
             native_a630_gpu_core_rest_got_words[17],
             native_a630_gpu_core_rest_got_words[18],
             native_a630_gpu_core_rest_got_words[19]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_hwcg_ok && native_a630_gpu_stage >= 28) {
    char row[240];
    snprintf(row, sizeof row, "[a630hh] ok=%u wrote=%u first=%u "
             "mask=%08x/%08x/%08x/%08x verify=%u restore=%u "
             "commit=%08x/%08x sptp=%08x",
             native_a630_gpu_hwcg_ok, native_a630_gpu_hwcg_written,
             native_a630_gpu_hwcg_mismatches,
             native_a630_gpu_hwcg_mismatch_mask[0],
             native_a630_gpu_hwcg_mismatch_mask[1],
             native_a630_gpu_hwcg_mismatch_mask[2],
             native_a630_gpu_hwcg_mismatch_mask[3],
             native_a630_gpu_hwcg_verify_bad,
             native_a630_gpu_hwcg_restore_bad,
             native_a630_gpu_hwcg_commit_got,
             native_a630_gpu_hwcg_commit_mask,
             native_a630_gpu_hwcg_sptprac);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_protect_ok && native_a630_gpu_stage >= 29) {
    char row[220];
    snprintf(row, sizeof row, "[a630cp] ok=%u wrote=%u first=%u "
             "mask=%08x/%08x verify=%u restore=%u idx=%u "
             "old=%08x want=%08x got=%08x",
             native_a630_gpu_protect_ok, native_a630_gpu_protect_written,
             native_a630_gpu_protect_first, native_a630_gpu_protect_mask[0],
             native_a630_gpu_protect_mask[1],
             native_a630_gpu_protect_verify_bad,
             native_a630_gpu_protect_restore_bad,
             native_a630_gpu_protect_verify_index,
             native_a630_gpu_protect_verify_old,
             native_a630_gpu_protect_verify_want,
             native_a630_gpu_protect_verify_got);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_g3d_ok && native_a630_gpu_stage >= 30) {
    char row[200];
    snprintf(row, sizeof row, "[a630s0] ok=%u pages=%u bad=%u holes=%u "
             "restore=%u sqe=%u/%08x fb=%llx+%x",
             native_a630_gpu_g3d_ok, native_a630_gpu_g3d_pages,
             native_a630_gpu_g3d_bad, native_a630_gpu_g3d_hole_bad,
             native_a630_gpu_g3d_restore_bad,
             native_a630_gpu_g3d_sqe_size,
             native_a630_gpu_g3d_sqe_hash,
             (unsigned long long)native_a630_gpu_g3d_fb_phys,
             native_a630_gpu_g3d_fb_size);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_cp_ok && native_a630_gpu_stage >= 31) {
    char row[200];
    snprintf(row, sizeof row, "[a630rb] ok=%u write=%u restore=%u "
             "wptr=%u rptr=%u status=%08x int=%08x smmu=%08x "
             "cpi=%08x prot=%08x st1=%08x fault=%08x",
             native_a630_gpu_cp_ok, native_a630_gpu_cp_write_bad,
             native_a630_gpu_cp_restore_bad, native_a630_gpu_cp_wptr,
             native_a630_gpu_cp_rptr, native_a630_gpu_cp_status,
             native_a630_gpu_cp_int, native_a630_gpu_cp_smmu_fsr,
             native_a630_gpu_cp_int_status, native_a630_gpu_cp_protect,
             native_a630_gpu_cp_status1, native_a630_gpu_cp_hw_fault);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_zap_ok && native_a630_gpu_stage >= 32) {
    char row[240];
    snprintf(row, sizeof row, "[a630pas] ok=%u scm=%u sup=%u "
             "init=%d setup=%d auth=%d shut=%d result=%08x "
             "trust=%08x/%08x wptr=%u rptr=%u bad=%u",
             native_a630_gpu_zap_ok, native_a630_gpu_zap_scm64,
             native_a630_gpu_zap_supported, native_a630_gpu_zap_init_rc,
             native_a630_gpu_zap_setup_rc, native_a630_gpu_zap_auth_rc,
             native_a630_gpu_zap_shutdown_rc, native_a630_gpu_zap_result,
             native_a630_gpu_zap_trust_before,
             native_a630_gpu_zap_trust_after,
             native_a630_gpu_zap_wptr, native_a630_gpu_zap_rptr,
             native_a630_gpu_zap_seg_bad);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_cm4_ok && native_a630_gpu_stage >= 33) {
    char row[160];
    snprintf(row, sizeof row, "[a630pm4] ok=%u wptr=%u rptr=%u "
             "mem=%08x/%08x", native_a630_gpu_cm4_ok,
             native_a630_gpu_cm4_wptr, native_a630_gpu_cm4_rptr,
             native_a630_gpu_cm4_mem0, native_a630_gpu_cm4_mem1);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_ib_ok && native_a630_gpu_stage >= 34) {
    char row[160];
    snprintf(row, sizeof row, "[a630ib] ok=%u wptr=%u rptr=%u "
             "mem=%08x/%08x", native_a630_gpu_ib_ok,
             native_a630_gpu_ib_wptr, native_a630_gpu_ib_rptr,
             native_a630_gpu_ib_mem0, native_a630_gpu_ib_mem1);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_fence_ok && native_a630_gpu_stage >= 35) {
    char row[160];
    snprintf(row, sizeof row, "[a630fence] ok=%u wptr=%u rptr=%u "
             "value=%08x stamp=%08x", native_a630_gpu_fence_ok,
             native_a630_gpu_fence_wptr, native_a630_gpu_fence_rptr,
             native_a630_gpu_fence_value,
             native_a630_gpu_fence_timestamp);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_fence_scratch && native_a630_gpu_stage >= 35) {
    char row[160];
    snprintf(row, sizeof row, "[a630fd] scratch=%08x post=%08x/%08x "
             "ib1=%u", native_a630_gpu_fence_scratch,
             native_a630_gpu_fence_post0, native_a630_gpu_fence_post1,
             native_a630_gpu_fence_ib1_rem);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_fence_base_cpi && native_a630_gpu_stage >= 35) {
    char row[200];
    snprintf(row, sizeof row, "[a630fe] cpi=%08x/%08x/%08x/%08x/%08x "
             "sqe=%08x", native_a630_gpu_fence_base_cpi,
             native_a630_gpu_fence_depth_cpi,
             native_a630_gpu_fence_color_cpi,
             native_a630_gpu_fence_ib_cpi,
             native_a630_gpu_fence_cpi,
             native_a630_gpu_fence_sqe_stat);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_draw_ok && native_a630_gpu_stage >= 36) {
    char row[220];
    snprintf(row, sizeof row, "[a630draw] ok=%u unmap=%u wptr=%u rptr=%u "
             "fence=%08x marker=%08x px=%08x/%08x/%08x cpi=%08x sqe=%08x",
             native_a630_gpu_draw_ok, native_a630_gpu_draw_unmap_ok,
             native_a630_gpu_draw_wptr, native_a630_gpu_draw_rptr,
             native_a630_gpu_draw_fence, native_a630_gpu_draw_marker,
             native_a630_gpu_draw_pixel0, native_a630_gpu_draw_pixel1,
             native_a630_gpu_draw_pixel2, native_a630_gpu_draw_cpi,
             native_a630_gpu_draw_sqe_stat);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_a630_gpu_kmd_ready_state && native_a630_gpu_stage >= 37) {
    char row[192];
    snprintf(row, sizeof row, "[a630kmd] ready=%u mapped=%u bufs=%u "
             "bytes=%u submits=%u fence=%u fault=%u",
             native_a630_gpu_kmd_ready_state, native_a630_gpu_kmd_mapped_state,
             native_a630_gpu_kmd_buffer_count,
             native_a630_gpu_kmd_buffer_bytes,
             native_a630_gpu_kmd_submit_count,
             native_a630_gpu_kmd_fence, native_a630_gpu_kmd_fault);
    at = put(out, at, cap, row, sizeof row);
  }
  // SDM845 Adreno 630 qualification. Keep a dedicated row so early printf
  // output cannot be lost from the rolling console ring.
  if (&native_a630_gpu_stage && native_a630_gpu_stage) {
    char row[240];
    snprintf(row, sizeof row, "[a630] stage=%u st=%u votes=%08x ahb=%08x memnoc=%08x snoc=%08x "
             "cxhw=%08x rcgcmd=%08x rcgcfg=%08x cxo=%08x cxgmu=%08x gx=%08x cx=%08x",
             native_a630_gpu_stage, native_a630_gpu_status, native_a630_gpu_votes,
             native_a630_gpu_ahb, native_a630_gpu_memnoc, native_a630_gpu_snoc,
             native_a630_gpu_cx_hwctrl, native_a630_gpu_rcg_cmd, native_a630_gpu_rcg_cfg,
             native_a630_gpu_cxo, native_a630_gpu_cx_gmu,
             native_a630_gpu_gx_gdscr, native_a630_gpu_cx_gdscr);
    at = put(out, at, cap, row, sizeof row);
  }
  // The payload's GPU addon (kern_exec.c native_gpu_addon_install): files in it (-1 none), written, already equal, failed, last error; then
  // the stage/status of the boot-time addon mounts (stage 5 = mounted and both entries visible): plugin, launchd job, wallpaper.
  if (&native_gpu_addon_files && &native_gpu_addon_stage) {
    char row[120];
    snprintf(row, sizeof row, "A files=%d wr=%d same=%d fail=%d err=%d mount=%d/%d mount2=%d/%d mount3=%d/%d mount4=%d/%d", native_gpu_addon_files,
             native_gpu_addon_written, native_gpu_addon_same, native_gpu_addon_failed, native_gpu_addon_error, native_gpu_addon_stage,
             native_gpu_addon_status, native_gpu_addon2_stage, native_gpu_addon2_status, &native_gpu_addon3_stage ? native_gpu_addon3_stage : 0,
             &native_gpu_addon3_status ? native_gpu_addon3_status : 0, &native_gpu_addon4_stage ? native_gpu_addon4_stage : 0,
             &native_gpu_addon4_status ? native_gpu_addon4_status : 0);
    at = put(out, at, cap, row, sizeof row);
  }
  // NativeDwc3 USB device-mode probe (drivers/NativeDwc3, native-dwc3-probe=1): stage (5 = done), status (0 ok), the probe
  // mode seen, GSNPSID, GCTL, DCFG, DSTS, DALEPENA, the GCTL current mode (2 = device), the QUSB2 PHY-ready bit, the GCC
  // USB30 GDSCR, and the read-only apps_smmu plan for stream 0x740 (slot/bank, -1 = none).
  if (&native_dwc3_stage && native_dwc3_mode) {
    char row[120];
    snprintf(row, sizeof row, "U st=%u rc=%d mode=%u id=%08x gctl=%08x dcfg=%08x dsts=%08x alep=%x cap=%u phy=%u gdsc=%08x smmu=%d/%d",
             native_dwc3_stage, native_dwc3_status, native_dwc3_mode, native_dwc3_gsnpsid, native_dwc3_gctl, native_dwc3_dcfg,
             native_dwc3_dsts, native_dwc3_dalepena, native_dwc3_prtcap, native_dwc3_phy_ready, native_dwc3_gcc_gdscr,
             native_dwc3_smmu_slot, native_dwc3_smmu_bank);
    at = put(out, at, cap, row, sizeof row);
    if (native_dwc3_failure) {
      snprintf(row, sizeof row, "U fail: %.100s", native_dwc3_failure);
      at = put(out, at, cap, row, sizeof row);
    }
    if (native_dwc3_smmu_error) {
      snprintf(row, sizeof row, "U smmu: %.100s", native_dwc3_smmu_error);
      at = put(out, at, cap, row, sizeof row);
    }
  }
  // The one-time copy of the OS volume's staged system apps into Data (kern_exec.c native_staged_apps_prepare): stage (2 copied, 3 copied
  // before, -1 no source), directories, files, MiB, failures and the last error.
  if (&native_staged_apps_stage) {
    char row[120];
    snprintf(row, sizeof row, "S st=%d dirs=%d files=%d mib=%d fail=%d err=%d", native_staged_apps_stage, native_staged_apps_dirs,
             native_staged_apps_files, native_staged_apps_mib, native_staged_apps_failed, native_staged_apps_error);
    at = put(out, at, cap, row, sizeof row);
    if (native_staged_apps_stage == 1 && &native_staged_apps_path) {
      snprintf(row, sizeof row, "S at %.100s", native_staged_apps_path);
      at = put(out, at, cap, row, sizeof row);
    }
  }
  // Power and volume buttons (ButtonProbe.cpp): stage (3 armed, negative the failed step), interrupts, reports, pressed mask, the power and
  // GPIO APIDs, interrupts of other APIDs cleared, PDC version, last error, spurious interrupts.
  if (&native_buttons_stats) {
    char row[120];
    snprintf(row, sizeof row, "B st=%d irq=%d rep=%d mask=%x apid=%d/%d off=%d pdc=%x err=%d spur=%d", native_buttons_stats[0], native_buttons_stats[1],
             native_buttons_stats[2], native_buttons_stats[3], native_buttons_stats[4], native_buttons_stats[5], native_buttons_stats[6],
             native_buttons_stats[7], native_buttons_stats[8], native_buttons_stats[9]);
    at = put(out, at, cap, row, sizeof row);
  }
  // Panel brightness (AppleARMBacklight.cpp): stage (3 published, negative the failed step), requests, last level, the levels read back from
  // both drivers at start, transfer errors, last failed M_IRQ status, both engines' protocol and clock configuration, last error.
  if (&native_backlight_stats) {
    char row[120];
    snprintf(row, sizeof row, "L st=%d req=%d lvl=%d a=%d b=%d xerr=%d irq=%x ea=%x eb=%x err=%d", native_backlight_stats[0], native_backlight_stats[1],
             native_backlight_stats[2], native_backlight_stats[3], native_backlight_stats[4], native_backlight_stats[5], native_backlight_stats[6],
             native_backlight_stats[7], native_backlight_stats[8], native_backlight_stats[9]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&boot_progress_ext_wide)
    for (unsigned i = 0; i < 2; ++i) {char row[120]; snprintf(row, sizeof row, "W%u %.111s", i, boot_progress_ext_wide[i]); at = put(out, at, cap, row, sizeof row);}
  // Every traced process's stacks (the banner shows only what fits the panel): role 0..3 are the boot-ui-focus slots, main thread in full
  // (symbolicate with unslid = address - cache slide), then its thread groups.
  if (&boot_ui_trace_role_rows) {
    static char rows[64][120];
    at = put(out, at, cap, "[stacks]", 10);
    for (unsigned role = 0; role < 4; ++role) {
      unsigned n = boot_ui_trace_role_rows(role, rows, 64, 2);   // 2: with each thread group's deeper frames
      for (unsigned i = 0; i < n; ++i) at = put(out, at, cap, rows[i], 120);
    }
  }
  if (&native_legacy_state_words) {
    static char words[240];
    if (native_legacy_state_words(words, sizeof words)) {at = put(out, at, cap, "[display state]", 16); at = put(out, at, cap, words, sizeof words);}
  }
  if (&native_legacy_prepare_report) {
    char row[220];
    native_legacy_prepare_report(row, sizeof row);
    at = put(out, at, cap, "[scanout prepare]", 18); at = put(out, at, cap, row, sizeof row);
  }
  if (&native_legacy_swap_timeline) {
    static char timeline[4096];
    if (native_legacy_swap_timeline(timeline, sizeof timeline)) {
      at = put(out, at, cap, "[swap timeline]", 16);
      for (char *line = timeline; *line && at + 130 < cap;) {
        char *end = strchr(line, '\n');
        if (end) *end = 0;
        at = put(out, at, cap, line, 120);
        if (!end) break;
        line = end + 1;
      }
    }
  }
  if (&native_adreno_metal_rows && native_adreno_metal_rows[0][0]) {
    at = put(out, at, cap, "[metal table]", 14);
    for (unsigned r = 0; r < 48 && at + 130 < cap; ++r)
      if (native_adreno_metal_rows[r][0]) at = put(out, at, cap, (const char *)native_adreno_metal_rows[r], 96);
  }
  // The framebuffer user clients' notification slots (is the render server's vsync registered?).
  if (&native_legacy_clients_dump) {
    static char dump[4096];
    unsigned n = native_legacy_clients_dump(dump, sizeof dump);
    if (n) {
      at = put(out, at, cap, "[mfb clients]", 14);
      for (char *line = dump; *line && at + 130 < cap;) {
        char *end = strchr(line, '\n');
        if (end) *end = 0;
        at = put(out, at, cap, line, 120);
        if (!end) break;
        line = end + 1;
      }
    }
  }
  // The display object's properties now (refresh intervals, timing, scale): the lines the original driver published.
  if (&native_legacy_properties_now) {
    static char props[7168];
    unsigned n = native_legacy_properties_now(props, sizeof props);
    if (n) {
      at = put(out, at, cap, "[display]", 10);
      // The XML is one long line; 116 characters per row with a prefix, and a tag per key on its own row so refresh/timing keys stand out.
      for (unsigned i = 0; i < n && at + 130 < cap; i += 116) {
        char row[124];
        snprintf(row, sizeof row, "D%03u %.116s", i / 116, props + i);
        at = put(out, at, cap, row, sizeof row);
      }
    }
  }
  // The traced processes' threads with the highest context-switch rate (they are idle in every stack sample but woken hundreds of times a second).
  if (&boot_ui_trace_hot_rows) {
    static char hot[16][120];
    unsigned n = boot_ui_trace_hot_rows(hot, 16);
    if (n) {char head[64]; snprintf(head, sizeof head, "[hot] kernel slide=%lx", (unsigned long)vm_kernel_slide); at = put(out, at, cap, head, sizeof head);}
    for (unsigned i = 0; i < n; ++i) at = put(out, at, cap, hot[i], 120);
  }
  // The four newest ring submissions (fence, ring range, then the words the CP reads) and the first words of their IBs: all that the
  // logs keep, so a stalled fence behind newer submissions is still shown.
  if (&native_adreno_ring_log_count && native_adreno_ring_log_count) {
    const uint32_t newest = native_adreno_ring_log_count - 1;
    for (unsigned back = 0; back < 4 && back < native_adreno_ring_log_count; ++back) {
      const volatile uint32_t *r = native_adreno_ring_log[(newest - back) & 3];
      char row[130];
      snprintf(row, sizeof row, "[ring] fence=%u ring %x..%x words=%u", r[0], r[1], r[2], r[3]);
      at = put(out, at, cap, row, sizeof row);
      const uint32_t words = r[3] < 112 ? r[3] : 112;
      for (uint32_t i = 0; i < words; i += 8) {
        int n = snprintf(row, sizeof row, "R%03x", i);
        for (uint32_t k = i; k < i + 8 && k < words && n > 0 && n < 110; ++k) n += snprintf(row + n, sizeof row - n, " %08x", r[4 + k]);
        at = put(out, at, cap, row, sizeof row);
      }
    }
  }
  if (&native_adreno_ib_log_count && native_adreno_ib_log_count) {
    const uint32_t newest = native_adreno_ib_log_count - 1;
    for (unsigned back = 0; back < 4 && back < native_adreno_ib_log_count; ++back) {
      const volatile uint32_t *r = native_adreno_ib_log[(newest - back) & 3];
      char row[130];
      snprintf(row, sizeof row, "[ib] fence=%u iova=%x%08x bytes=%u", r[0], r[2], r[1], r[3]);
      at = put(out, at, cap, row, sizeof row);
      for (uint32_t i = 0; i < 28; i += 8) {
        int n = snprintf(row, sizeof row, "I%02x", i);
        for (uint32_t k = i; k < i + 8 && k < 28 && n > 0 && n < 110; ++k) n += snprintf(row + n, sizeof row - n, " %08x", r[4 + k]);
        at = put(out, at, cap, row, sizeof row);
      }
    }
  }
  // The fence page, word by word as DRAM holds it and as the CPU's cacheable alias reads it (the CP writes the timestamps with a GPU-side write).
  if (&native_adreno_fence_phys && native_adreno_fence_phys && &native_adreno_dram_read32 && native_adreno_dram_read32 && &native_adreno_cached_read32 &&
      native_adreno_cached_read32) {
    char row[130];
    int n = snprintf(row, sizeof row, "[fence page] pa=%llx dram:", (unsigned long long)native_adreno_fence_phys);
    for (unsigned w = 0; w < 8 && n > 0 && n < 110; ++w) {uint32_t v = 0xdead; native_adreno_dram_read32(native_adreno_fence_phys + 4 * w, &v); n += snprintf(row + n, sizeof row - n, " %x", v);}
    at = put(out, at, cap, row, sizeof row);
    n = snprintf(row, sizeof row, "[fence page] cached:");
    for (unsigned w = 0; w < 8 && n > 0 && n < 110; ++w) {uint32_t v = 0xdead; native_adreno_cached_read32(native_adreno_fence_phys + 4 * w, &v); n += snprintf(row + n, sizeof row - n, " %x", v);}
    at = put(out, at, cap, row, sizeof row);
  }
  // Kernel GPU methods by number: calls, failures, last status and total time (the calls of the last 2 s are the difference of two slots).
  if (&native_adreno_method_stats) {
    char row[130];
    int n = snprintf(row, sizeof row, "[gpu methods] n:calls/fail/us");
    for (unsigned m = 1; m < 20; ++m) {
      if (!native_adreno_method_stats[m][0]) continue;
      if (n > 100) {at = put(out, at, cap, row, sizeof row); n = snprintf(row, sizeof row, "[gpu methods+]");}
      n += snprintf(row + n, sizeof row - n, " %u:%u/%u/%u", m, native_adreno_method_stats[m][0], native_adreno_method_stats[m][1], native_adreno_method_stats[m][3]);
    }
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_adreno_vm_phase_us && (native_adreno_vm_phase_us[0][0] || native_adreno_vm_phase_us[1][0])) {
    char row[170];
    for (unsigned k = 0; k < 2; ++k) {
      const volatile uint64_t *p = native_adreno_vm_phase_us[k];
      if (!p[0]) continue;
      snprintf(row, sizeof row, "[vm %s] n=%llu us: observe1=%llu %s=%llu batch=%llu observe2=%llu %s=%llu max=%llu MiB=%llu", k ? "unmap" : "map",
               (unsigned long long)p[0], (unsigned long long)p[1], k ? "acquire" : "publish", (unsigned long long)p[2], (unsigned long long)p[3],
               (unsigned long long)p[4], k ? "retire" : "-", (unsigned long long)p[5], (unsigned long long)p[6], (unsigned long long)(p[7] >> 20));
      at = put(out, at, cap, row, sizeof row);
    }
  }
  if (&native_adreno_pool_stats) {
    char row[200];
    snprintf(row, sizeof row, "[bo pool] %u MiB (last reserve status %x, wc %x): %u BOs from it, %u fell back, in use %u MiB (peak %u) | scattered: %u BOs %u spans | import spans %u",
             native_adreno_pool_stats[0], native_adreno_pool_status, &native_adreno_pool_wc ? native_adreno_pool_wc : 0, native_adreno_pool_stats[1], native_adreno_pool_stats[2], native_adreno_pool_stats[3],
             native_adreno_pool_stats[4], native_adreno_pool_stats[5], native_adreno_pool_stats[6], native_adreno_pool_stats[7]);
    at = put(out, at, cap, row, sizeof row);
  }
  // GPU clients: name opens/refused/closes, live slot (- none), highest GPU address its mappings reached (MiB), last refusal.
  if (&native_adreno_client_log) {
    char row[400];
    size_t used = (size_t)snprintf(row, sizeof row, "[gpu clients]");
    for (unsigned i = 0; i < 8 && native_adreno_client_log[i].name[0] && used < sizeof row; ++i) {
      const struct native_adreno_client_record *r = &native_adreno_client_log[i];
      char slot[8];
      if (r->slot < 8) snprintf(slot, sizeof slot, "%u", r->slot); else snprintf(slot, sizeof slot, "-");
      used += (size_t)snprintf(row + used, sizeof row - used, " %.19s %u/%u/%u s%s %uM r%x", r->name, r->opens, r->refused, r->closes, slot,
                               r->peak_mib, r->last_refusal);
    }
    at = put(out, at, cap, row, sizeof row);
  }
  // [gpu windows]: per client window the mappings that fell outside it (count, last size KiB, last end MiB), the latest failed mount (stage 1 no free
  // slot, 2 core open, 3 window scope; status; slot; count), then one line per process other than the render server: why its Metal device failed.
  if (&native_adreno_window_overflow && &native_adreno_mount_fail) {
    char row[300];
    snprintf(row, sizeof row, "[gpu windows] ovf %u/%uK/%uM %u/%uK/%uM %u/%uK/%uM %u/%uK/%uM | mount fail stage %u st %x slot %u n %u",
             native_adreno_window_overflow[0][0], native_adreno_window_overflow[0][1], native_adreno_window_overflow[0][2],
             native_adreno_window_overflow[1][0], native_adreno_window_overflow[1][1], native_adreno_window_overflow[1][2],
             native_adreno_window_overflow[2][0], native_adreno_window_overflow[2][1], native_adreno_window_overflow[2][2],
             native_adreno_window_overflow[3][0], native_adreno_window_overflow[3][1], native_adreno_window_overflow[3][2],
             native_adreno_mount_fail[0], native_adreno_mount_fail[1], native_adreno_mount_fail[2], native_adreno_mount_fail[3]);
    at = put(out, at, cap, row, sizeof row);
    if (&native_adreno_client_text)
      for (unsigned i = 0; i < 4 && native_adreno_client_text[i].name[0]; ++i) {
        snprintf(row, sizeof row, "[gpu client text] %.19s: %.63s", native_adreno_client_text[i].name, native_adreno_client_text[i].text);
        at = put(out, at, cap, row, sizeof row);
      }
  }
  if (&native_adreno_metal_askers) {
    char row[400];
    size_t used = (size_t)snprintf(row, sizeof row, "[metal askers]");
    for (unsigned i = 0; i < 12 && native_adreno_metal_askers[i].name[0] && used < sizeof row; ++i)
      used += (size_t)snprintf(row + used, sizeof row - used, " %.19s:%u", native_adreno_metal_askers[i].name, native_adreno_metal_askers[i].reads);
    at = put(out, at, cap, row, sizeof row);
  }
  // The IO-coherence proof (GpuPowerProbe coherenceProbe) and the maintenance passes it saved: map, unmap, submission, completion.
  if (&native_gpu_coherence_row && native_gpu_coherence_row[0]) {
    char row[260];
    snprintf(row, sizeof row, "[coherence] %.110s | on=%u skipped map=%u unmap=%u submit=%u complete=%u | fence pauses slept=%llu spun=%llu",
             native_gpu_coherence_row,
             &native_adreno_io_coherent ? native_adreno_io_coherent : 0, &native_adreno_coherent_skips ? native_adreno_coherent_skips[0] : 0,
             &native_adreno_coherent_skips ? native_adreno_coherent_skips[1] : 0, &native_adreno_coherent_skips ? native_adreno_coherent_skips[2] : 0,
             &native_adreno_coherent_skips ? native_adreno_coherent_skips[3] : 0,
             (unsigned long long)(&native_gpu_idle_sleeps ? native_gpu_idle_sleeps : 0), (unsigned long long)(&native_gpu_idle_spins ? native_gpu_idle_spins : 0));
    at = put(out, at, cap, row, sizeof row);
  }
  // Edge contacts (drivers/NativeHidInput edge::): wrapper installed, contacts begun, of them from an edge, events skipped.
  if (&native_touch_edge_stats) {
    char row[100];
    snprintf(row, sizeof row, "[touch edge] installed=%u contacts=%u from_edge=%u skipped=%u", native_touch_edge_stats[0],
             native_touch_edge_stats[1], native_touch_edge_stats[2], native_touch_edge_stats[3]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_touch_stage_req && native_touch_stage_req && &native_touch_rows && &fajita_touch_rows) {
    at = put(out, at, cap, "[fajita touch]", 16);
    at = put(out, at, cap, native_touch_rows[0], sizeof native_touch_rows[0]);
    for (unsigned i = 0; i < 10; ++i) if (fajita_touch_rows[i][0]) at = put(out, at, cap, fajita_touch_rows[i], sizeof fajita_touch_rows[i]);
  }
  // The submissions' write-combine work: audits, IB lines compared and found dirty, pages set back to write-combined, the re-assertion's
  // total time, and the CPU cache maintenance passes (count, total ms, MiB).
  if (&native_adreno_wc_audit && &native_adreno_reassert_ticks && &native_adreno_cache_stats) {
    uint64_t f = 0;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    if (!f) f = 19200000;
    char row[200];
    snprintf(row, sizeof row, "[wc] audited=%u lines=%u dirty=%u reset=%u reassert_ms=%llu | maintenance passes=%llu ms=%llu MiB=%llu",
             native_adreno_wc_audit[0], native_adreno_wc_audit[1], native_adreno_wc_audit[2], native_adreno_wc_audit[5],
             (unsigned long long)(native_adreno_reassert_ticks * 1000 / f), (unsigned long long)native_adreno_cache_stats[3],
             (unsigned long long)(native_adreno_cache_stats[0] * 1000 / f), (unsigned long long)(native_adreno_cache_stats[1] >> 20));
    at = put(out, at, cap, row, sizeof row);
  }
  // CPU clusters and L3 as voted (CpuFreqProbe, refreshed every round) and the GPU's initial HFI perf/bandwidth vote.
  if (&native_cpufreq_row && native_cpufreq_row[0]) {
    char row[200];
    snprintf(row, sizeof row, "[clocks] %.118s | gpu perf %u bw %u", native_cpufreq_row, &native_gpu_perf_vote ? native_gpu_perf_vote[0] : 0,
             &native_gpu_perf_vote ? native_gpu_perf_vote[1] : 0);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&fajita_cpufreq_rows)
    for (unsigned i = 0; i < 6; ++i) if (fajita_cpufreq_rows[i][0]) at = put(out, at, cap, fajita_cpufreq_rows[i], sizeof fajita_cpufreq_rows[i]);
  // CPU placement (patches/xnu/fajita-pcpu.patch, pcpu=/rcpu=): masks, choose_processor counters, each CPU as XNU sees it, busy shares.
  for (unsigned i = 0; i < 2; ++i) if (sched_pcpu_rows[i][0]) at = put(out, at, cap, sched_pcpu_rows[i], sizeof sched_pcpu_rows[i]);
  if (&native_adreno_export_stats && (native_adreno_export_stats[0] || native_adreno_export_stats[1])) {
    char row[120];
    snprintf(row, sizeof row, "[export] pieces=%u refused=%u generation=%u bytes=%u | complete generation=%u bytes=%u", native_adreno_export_stats[0],
             native_adreno_export_stats[1], native_adreno_export_stats[2], native_adreno_export_stats[3], export_ready, export_ready_bytes);
    at = put(out, at, cap, row, sizeof row);
  }
  // WiFi bring-up (WifiProbe.cpp): stage, GCC votes, PCIe0 GDSC, halted branches, WLAN_EN/SW_CTRL/PERST# pins, LTSSM, root port ID, link.
  if (&native_wifi_stats && native_wifi_stats[0]) {
    char row[160];
    snprintf(row, sizeof row, "[wifi] st=%d v8=%x v0=%x gdsc=%x off=%x gpio=%06x ltssm=%x id=%08x lnk=%08x phy=%x", (int)native_wifi_stats[0],
             native_wifi_stats[1], native_wifi_stats[2], native_wifi_stats[3], native_wifi_stats[4], native_wifi_stats[5], native_wifi_stats[6],
             native_wifi_stats[7], native_wifi_stats[8], native_wifi_stats[9]);
    at = put(out, at, cap, row, sizeof row);
  }
  // Touch strokes in panel pixels as the digitizer published them (y mirrored, 0 = the edge the UI calls top): where each finger came
  // down and lifted, how long and over how many frames, and the extent of every contact so far (edge gestures need the outer pixels).
  if (&native_touch_stroke_count && &native_touch_strokes && &native_touch_extent && native_touch_stroke_count) {
    char row[160];
    const uint32_t n = native_touch_stroke_count;
    snprintf(row, sizeof row, "[touch] strokes=%u extent x %d..%d y %d..%d (px of 3048x2032)", n, native_touch_extent[0] / 10,
             native_touch_extent[1] / 10, native_touch_extent[2] / 10, native_touch_extent[3] / 10);
    at = put(out, at, cap, row, sizeof row);
    for (uint32_t k = n > 16 ? n - 16 : 0; k < n; ++k) {
      const volatile int32_t *r = native_touch_strokes[k & 15];
      snprintf(row, sizeof row, "TS%u t=%u.%03us %ums (%d,%d)->(%d,%d) f%d", k, (uint32_t)r[0] / 1000, (uint32_t)r[0] % 1000, (uint32_t)r[1],
               r[2] / 10, r[3] / 10, r[4] / 10, r[5] / 10, r[6]);
      at = put(out, at, cap, row, sizeof row);
    }
  }
  if (&native_swipe_stats && native_swipe_stats[3]) {
    char row[140];
    snprintf(row, sizeof row, "[swipe] done=%u first=%u.%03us last=%u.%03us frames=%u tap=%u.%03us home=%u.%03us", native_swipe_stats[0],
             native_swipe_stats[1] / 1000, native_swipe_stats[1] % 1000, native_swipe_stats[2] / 1000, native_swipe_stats[2] % 1000,
             native_swipe_stats[3], native_swipe_stats[4] / 1000, native_swipe_stats[4] % 1000, native_swipe_stats[5] / 1000,
             native_swipe_stats[5] % 1000);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_adreno_map_fail && native_adreno_map_fail[0][1]) {
    char row[170];
    int n = snprintf(row, sizeof row, "[map fails]");
    for (unsigned k = 0; k < 5 && native_adreno_map_fail[k][1]; ++k) n += snprintf(row + n, sizeof row - n, " %x x%u", native_adreno_map_fail[k][0], native_adreno_map_fail[k][1]);
    snprintf(row + n, sizeof row - n, " | at last: spans=%u objects=%u iova_pfn=%x handle=%x", native_adreno_map_fail[5][0], native_adreno_map_fail[5][1], native_adreno_map_fail[6][0], native_adreno_map_fail[6][1]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_adreno_fence_wait && native_adreno_fence_wait[0]) {
    char row[160];
    snprintf(row, sizeof row, "[fence wait] calls=%u timeouts=%u last timed-out fence=%u gpu wrote=%u submitted=%u completed=%u no-job=%u refused fence=%u",
             native_adreno_fence_wait[0], native_adreno_fence_wait[1], native_adreno_fence_wait[2], native_adreno_fence_wait[3],
             native_adreno_fence_wait[4], native_adreno_fence_wait[5], native_adreno_fence_wait[6], native_adreno_fence_wait[7]);
    at = put(out, at, cap, row, sizeof row);
    // The callers' waits (int-147): the polls above run under the connection lock, the pauses between them outside it.
    if (&native_adreno_wait_outer && native_adreno_wait_outer[0]) {
      snprintf(row, sizeof row, "[fence wait] outer waits=%llu us=%llu pauses outside the lock=%llu longest=%lluus",
               (unsigned long long)native_adreno_wait_outer[0], (unsigned long long)native_adreno_wait_outer[1],
               (unsigned long long)native_adreno_wait_outer[2], (unsigned long long)native_adreno_wait_outer[3]);
      at = put(out, at, cap, row, sizeof row);
    }
  }
  if (&native_gop_wait_stats && native_gop_wait_stats[0]) {
    char row[160];
    snprintf(row, sizeof row, "[scanout wait] calls=%llu timeouts=%llu asked=%llums last=%lluus min=%lluus max=%lluus mean=%lluus", native_gop_wait_stats[0],
             native_gop_wait_stats[1], native_gop_wait_stats[2], native_gop_wait_stats[3] / 1000, native_gop_wait_stats[4] / 1000,
             native_gop_wait_stats[5] / 1000, native_gop_wait_stats[1] ? native_gop_wait_stats[6] / native_gop_wait_stats[1] / 1000 : 0);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_adreno_view_diag && native_adreno_view_diag[0]) {
    char row[120];
    snprintf(row, sizeof row, "[bo views] calls=%u new=%u cached=%u refused=%u last=%x inside=%u", native_adreno_view_diag[0], native_adreno_view_diag[1],
             native_adreno_view_diag[2], native_adreno_view_diag[3], native_adreno_view_diag[4], native_adreno_view_diag[5]);
    at = put(out, at, cap, row, sizeof row);
  }
  if (&native_adreno_import_diag && native_adreno_import_diag[0]) {
    char row[160];
    at = put(out, at, cap, "[import]", 9);
    snprintf(row, sizeof row, "calls=%llu refused=%llu last: st=%llx stage=%llu bytes=%llx addr=%llx | first: st=%llx stage=%llu bytes=%llx addr=%llx",
             native_adreno_import_diag[0], native_adreno_import_diag[1], native_adreno_import_diag[2], native_adreno_import_diag[3],
             native_adreno_import_diag[4], native_adreno_import_diag[5], native_adreno_import_diag[6], native_adreno_import_diag[7],
             native_adreno_import_diag[8], native_adreno_import_diag[9]);
    at = put(out, at, cap, row, sizeof row);
    snprintf(row, sizeof row, "stage_now=%u refused_page pa=%llx offset=%llx", native_adreno_import_stage, native_adreno_import_fail_pa,
             native_adreno_import_fail_offset);
    at = put(out, at, cap, row, sizeof row);
  }
  if (boot_log_reset_probe_text[0]) {
    if (&boot_reset_probe) boot_reset_probe(boot_log_reset_probe_text, sizeof boot_log_reset_probe_text);   // live watchdog counters
    at = put(out, at, cap, "[reset]", 8);
    at = put(out, at, cap, boot_log_reset_probe_text, sizeof boot_log_reset_probe_text);
    if (boot_log_reset_mark[0]) at = put(out, at, cap, boot_log_reset_mark, sizeof boot_log_reset_mark);
    if (boot_log_reset_watchdog[0]) at = put(out, at, cap, boot_log_reset_watchdog, sizeof boot_log_reset_watchdog);
    if (boot_log_reset_result[0]) at = put(out, at, cap, boot_log_reset_result, sizeof boot_log_reset_result);
  }
  if (boot_diag_status) {
    char row[120];
    snprintf(row, sizeof row, "[diag] status=%d files=%u skipped=%u errors=%u bytes=%u first=%u", boot_diag_status, &boot_diag_files ? boot_diag_files : 0,
             &boot_diag_skipped ? boot_diag_skipped : 0, &boot_diag_errors ? boot_diag_errors : 0, diag_bytes, diag_first);
    at = put(out, at, cap, row, sizeof row);
  }
  // The signed-text fixups given as text-fixupN boot arguments: how many parsed and how many page writes they made.
  if (&cs_text_fixup_parsed && cs_text_fixup_parsed) {
    char row[64];
    snprintf(row, sizeof row, "[text fixup] parsed=%u applied=%u", cs_text_fixup_parsed, cs_text_fixup_applied);
    at = put(out, at, cap, row, sizeof row);
  }
  // Which processes were started and ended (BootProgress.c census) and the throw site of the last uncaught exception (kits BootFaultProbe.c).
  if (&boot_progress_spawn_rows) {
    static char spawn[16384];
    const size_t n = boot_progress_spawn_rows(spawn, sizeof spawn);
    if (n) {
      at = put(out, at, cap, "[spawn]", 8);
      for (char *line = spawn; *line;) {
        char *end = strchr(line, '\n');
        const size_t len = end ? (size_t)(end - line) : strlen(line);
        at = put(out, at, cap, line, len);
        if (!end) break;
        line = end + 1;
      }
    }
  }
  // The sampling profile (BootProgress.c): which processes the interrupts landed in and where, at most 6 KiB of the slot.
  if (&boot_progress_profile_rows) {
    static char profile[6144];
    const size_t n = boot_progress_profile_rows(profile, sizeof profile);
    if (n) {
      at = put(out, at, cap, "[profile]", 10);
      for (char *line = profile; *line;) {
        char *end = strchr(line, '\n');
        const size_t len = end ? (size_t)(end - line) : strlen(line);
        at = put(out, at, cap, line, len);
        if (!end) break;
        line = end + 1;
      }
    }
  }
  if (&boot_progress_panic_text && boot_progress_panic_text[0]) {
    at = put(out, at, cap, "[panic]", 8);
    at = put(out, at, cap, boot_progress_panic_text, 256);
  }
  return at;
}

// The message buffer, oldest byte first, NUL-padded to LogMsgBlocks blocks; returns the bytes copied.
static uint32_t copy_msgbuf(uint8_t *out) {
  memset(out, 0, LogMsgBlocks * LogBlock);
  struct boot_log_msgbuf *m = msgbufp;
  if (!m || !m->msg_bufc || m->msg_size <= 0) return 0;
  int size = m->msg_size, x = m->msg_bufx;
  if (x < 0 || x >= size) x = 0;
  uint32_t n = 0;
  for (int i = 0; i < size && n < LogMsgBlocks * LogBlock; ++i) {
    char c = m->msg_bufc[(x + i) % size];
    if (c) out[n++] = (uint8_t)c;
  }
  return n;
}

static void writer(void *arg, wait_result_t result) {
  (void)arg; (void)result;
  thread_set_thread_name(current_thread(), "boot_log");
  uint64_t first = 0, blocks = 0;
  const char *why = "";
  boot_log_state = 1;
  // The window exists once NativeUfs has read the root layout; until then the open is refused ("no root layout").
  while (!native_ufs_log_open(&first, &blocks, &why)) {
    if (strcmp(why, "no root layout")) {boot_log_state = 3; return;}
    IOSleep(1000);
  }
  boot_log_first_lba = first;
  const uint32_t slot_count = (uint32_t)((blocks - LogSlotFirst) / LogSlotBlocks);
  if (&native_ufs_export_blocks && &native_ufs_export_write) {
    IOLockLock(export_lock);
    export_region = (uint32_t)native_ufs_export_blocks();
    IOLockUnlock(export_lock);
  }
  struct boot_log_header h;
  memset(&h, 0, sizeof h);
  memcpy(h.magic, "SHLOG001", 8);
  h.version = 4; h.header_bytes = sizeof h;
  h.export_blocks = export_region; h.export_below = export_region; h.boot_id = log_ticks(); h.first_lba = first; h.window_blocks = (uint32_t)blocks;
  h.msg_first = LogMsgFirst; h.msg_blocks = LogMsgBlocks; h.slot_first = LogSlotFirst; h.slot_blocks = LogSlotBlocks; h.slot_count = slot_count;
  h.gpt_open = h.gpt_last = &native_ufs_store_gpt_check ? native_ufs_store_gpt_check() : 0xff;
  if (&boot_progress_tag) strlcpy(h.tag, boot_progress_tag(), sizeof h.tag);
  uint64_t f = 0; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f)); if (!f) f = 19200000;
  const uint64_t start = log_ticks();
  boot_log_slot_count = slot_count;
  boot_log_live = &h;   // the writer never returns while the window is open, so its header outlives any panic flush
  // The reboot-into-fastboot path, read only: PSCI features and the PMIC cell. sheng-autoreset=<seconds of log time> then writes the cell and
  // restarts once, after that round's log is on the medium, but only when the probe found the cell writable.
  uint32_t autoreset = 0;
  int reset_ok = 0, reset_tried = 0;
  if (&boot_reset_probe) {
    reset_ok = boot_reset_probe(boot_log_reset_probe_text, sizeof boot_log_reset_probe_text) == 0;
    PE_parse_boot_argn("sheng-autoreset", &autoreset, sizeof autoreset);
    // An unattended run must come back even if this loop never reaches its deadline (int-229 stayed on the desktop past it): mark the
    // cell now, so any restart is fastboot, and let the hypervisor's watchdog restart the tablet a minute after the deadline at the latest.
    if (autoreset && reset_ok && &boot_reset_mark_bootloader) boot_reset_mark_bootloader(boot_log_reset_mark, sizeof boot_log_reset_mark);
    if (autoreset && reset_ok && &boot_reset_watchdog) boot_reset_watchdog(autoreset + 60, boot_log_reset_watchdog, sizeof boot_log_reset_watchdog);
  }
  // sheng-diag-export=<seconds of log time>: export the diagnostic files once then (set it shortly before sheng-autoreset).
  uint32_t diag_at = 0;
  if (&boot_diag_scan && &boot_diag_stream) PE_parse_boot_argn("sheng-diag-export", &diag_at, sizeof diag_at);
  uint32_t errors = 0;
  boot_log_state = 2;
  for (;;) {
    const unsigned now = (unsigned)((log_ticks() - start) / f);
    int ok = 1;
    // Text slot, then the message buffer, then the header that makes both visible.
    memset(boot_log_buffer, 0, LogSlotBlocks * LogBlock);
    compose((char *)boot_log_buffer, LogSlotBlocks * LogBlock, h.slots_written, now);
    ok &= native_ufs_log_write(LogSlotFirst + (uint64_t)(h.slots_written % slot_count) * LogSlotBlocks, LogSlotBlocks, boot_log_buffer);
    h.msg_bytes = copy_msgbuf(boot_log_buffer);
    ok &= native_ufs_log_write(LogMsgFirst, LogMsgBlocks, boot_log_buffer);
    if (ok) ++h.slots_written;
    else ++h.write_errors;
    // The newest complete export is already on the medium; the header names it.
    IOLockLock(export_lock);
    h.export_generation = export_ready; h.export_bytes = export_ready_bytes; h.export_first = export_ready_first;
    h.diag_first = diag_first; h.diag_bytes = diag_bytes;
    IOLockUnlock(export_lock);
    if (diag_at && now >= diag_at && !boot_diag_status) {
      thread_t diag;
      boot_diag_status = 1;
      if (kernel_thread_start_priority(diag_thread, NULL, MINPRI_KERNEL, &diag) == KERN_SUCCESS) thread_deallocate(diag);
      else boot_diag_status = -10;
    }
    h.uptime_s = now; h.rounds = ++boot_log_rounds; h.state = boot_log_state;
    // Every 30 rounds the GPT is read back; any change stops the writer for good.
    if (&native_ufs_store_gpt_check && !(h.rounds % 30)) h.gpt_last = native_ufs_store_gpt_check();
    memset(boot_log_buffer, 0, LogBlock);
    memcpy(boot_log_buffer, &h, sizeof h);
    ok &= native_ufs_log_write(0, 1, boot_log_buffer);
    ok &= native_ufs_log_sync();
    if (!ok) {boot_log_errors = ++errors;} else errors = 0;
    if (errors >= LogMaxErrors) {boot_log_live = 0; boot_log_state = 3; return;}
    if (h.gpt_last != h.gpt_open) {boot_log_live = 0; boot_log_state = 4; return;}
    if (autoreset && now >= autoreset && !reset_tried && ok) {
      reset_tried = 1;
      if (!reset_ok) strlcpy(boot_log_reset_result, "autoreset skipped: the probe found no writable cell", sizeof boot_log_reset_result);
      else {
        // The text is only readable if the reset is refused; on success the tablet restarts into fastboot.
        int rc = boot_reset_bootloader(boot_log_reset_result, sizeof boot_log_reset_result);
        char tail[24]; snprintf(tail, sizeof tail, " (returned %d)", rc);
        strlcat(boot_log_reset_result, tail, sizeof boot_log_reset_result);
      }
    }
    IOSleep(LogPeriodMs);
  }
}

// fajita: the panic screen (scripts/xnu-panic-screen.c) calls this once, with interrupts masked, after it drew the message (which it also
// copied to boot_progress_panic_text): one last slot with the panic text, the message buffer and the header (state 5), then a cache sync,
// all through NativeUfs's lock-free panic mode. Nothing that takes a lock runs here; a command in flight makes it give up.
void boot_log_panic_flush(void) {
  struct boot_log_header *h = boot_log_live;
  if (!h || !boot_log_buffer || !boot_log_slot_count || !&native_ufs_panic_mode) return;
  native_ufs_panic_mode();
  int ok = 1;
  memset(boot_log_buffer, 0, LogSlotBlocks * LogBlock);
  int n = snprintf((char *)boot_log_buffer, LogSlotBlocks * LogBlock, "[panic] round %u\n", h->rounds);
  if (&boot_progress_panic_text && n > 0) strlcat((char *)boot_log_buffer, boot_progress_panic_text, LogSlotBlocks * LogBlock);
  ok &= native_ufs_log_write(LogSlotFirst + (uint64_t)(h->slots_written % boot_log_slot_count) * LogSlotBlocks, LogSlotBlocks, boot_log_buffer);
  h->msg_bytes = copy_msgbuf(boot_log_buffer);
  ok &= native_ufs_log_write(LogMsgFirst, LogMsgBlocks, boot_log_buffer);
  if (ok) ++h->slots_written;
  h->state = 5;
  memset(boot_log_buffer, 0, LogBlock);
  memcpy(boot_log_buffer, h, sizeof *h);
  ok &= native_ufs_log_write(0, 1, boot_log_buffer);
  native_ufs_log_sync();
}

// Called by the board page's monitor once a second; starts the writer the first time when sheng-log=1.
extern void armcpu_wdog_pet(void) __attribute__((weak_import));
void boot_log_tick(unsigned now) {
  (void)now;
  if (&armcpu_wdog_pet) armcpu_wdog_pet();   // fajita: once a second from the monitor thread (see ArmCpu fajita-wdog)
  sched_pcpu_tick();   // rcpu= as CPUs come online, and the [sched] rows every 5 s
  if (boot_log_started) return;
  boot_log_started = 1;
  uint32_t mode = 0;
  if (!PE_parse_boot_argn("sheng-log", &mode, sizeof mode) || mode != 1) return;
  if (!&native_ufs_log_open || !&native_ufs_log_write || !&native_ufs_log_sync) return;
  boot_log_buffer = (uint8_t *)IOMallocAligned(LogMsgBlocks * LogBlock, LogBlock);
  if (!boot_log_buffer) return;
  export_lock = IOLockAlloc();
  thread_t thread;
  if (kernel_thread_start_priority(writer, 0, BASEPRI_KERNEL, &thread) == KERN_SUCCESS) thread_deallocate(thread);
}
