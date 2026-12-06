/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_GMU_BOOT_H
#define NATIVE_A630_GMU_BOOT_H

#include "NativeA630Gmu.h"
#include "NativeA630Rsc.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NativeA630GmuLogBytes = 0x4000u,
    NativeA630GmuHfiTableBytes = 24u,
    NativeA630GmuHfiQueueBytes = 48u,
    NativeA630GmuHfiQueueCount = 3u
};

enum NativeA630GmuBootResult {
    NativeA630GmuBootOk = 0,
    NativeA630GmuBootNull,
    NativeA630GmuBootProfile,
    NativeA630GmuBootState,
    NativeA630GmuBootFirmware,
    NativeA630GmuBootMemory,
    NativeA630GmuBootPrecondition,
    NativeA630GmuBootIo,
    NativeA630GmuBootWait,
    NativeA630GmuBootReadback,
    NativeA630GmuBootTimeout,
    NativeA630GmuBootHfi,
    NativeA630GmuBootRestore
};

enum NativeA630GmuBootPhase {
    NativeA630GmuBootPhaseNone = 0,
    NativeA630GmuBootPhaseValidate,
    NativeA630GmuBootPhaseMemory,
    NativeA630GmuBootPhaseHfiMemory,
    NativeA630GmuBootPhaseRsc,
    NativeA630GmuBootPhaseFirmware,
    NativeA630GmuBootPhaseBootRegisters,
    NativeA630GmuBootPhaseRelease,
    NativeA630GmuBootPhaseFirmwareInit,
    NativeA630GmuBootPhaseGx,
    NativeA630GmuBootPhaseHfi,
    NativeA630GmuBootPhaseRunning,
    NativeA630GmuBootPhaseHalt,
    NativeA630GmuBootPhaseRestore
};

/* CPU views into the exact GMU address-space layout prepared by the board.
 * prepare() must allocate and map dummy at 0x60000000, debug at 0x60001000,
 * log at profile->gmu_log_iova, and HFI at profile->gmu_hfi_iova. The log and
 * HFI views are returned here; all other backing pages remain board-owned.
 * flush() must make CPU writes visible to the GMU without invalidating the
 * returned CPU views. release() tears down the complete mapping only after the
 * caller has returned CM3 to reset. */
struct NativeA630GmuMemory {
    volatile uint8_t *hfi;
    size_t hfi_bytes;
    volatile uint8_t *log;
    size_t log_bytes;
};

struct NativeA630GmuMemoryOps {
    void *cookie;
    int (*prepare)(void *cookie, const struct NativeA630Profile *profile,
        struct NativeA630GmuMemory *memory);
    int (*flush)(void *cookie, const volatile void *base, size_t bytes);
    int (*release)(void *cookie);
};

struct NativeA630GmuBootConfig {
    const struct NativeA630Profile *profile;
    const struct NativeA630Io *io;
    const struct NativeA630Gmu *qualification;
    const void *firmware;
    size_t firmware_bytes;
    struct NativeA630GmuMemoryOps memory;
    void *wait_cookie;
    int (*wait_us)(void *cookie, uint32_t microseconds);
};

/* Persistent state for one cold-start transaction. qualification supplies the
 * pre-boot ITCM backup taken by NativeA630GmuQualify(). The object must remain
 * allocated until NativeA630GmuBootStop() completes. */
struct NativeA630GmuBoot {
    struct NativeA630GmuBootConfig config;
    struct NativeA630GmuMemory memory;
    struct NativeA630Rsc rsc;
    uint32_t boot_backup[NativeA630GmuBootRegisterCount];
    uint32_t old_ao_mask;
    uint32_t old_gmu_mask;
    uint32_t old_hfi_init;
    uint32_t init_selector;
    uint32_t init_mask;
    uint32_t init_want;
    uint32_t init_result;
    uint32_t hfi_status;
    uint32_t boot_written;
    uint32_t restore_mismatches;
    enum NativeA630GmuBootResult result;
    enum NativeA630GmuBootPhase phase;
    bool memory_prepared;
    bool masks_changed;
    bool hfi_init_changed;
    bool released;
    bool running;
    bool hfi_started;
};

/* Performs the firmware-init half of one legacy A630 GMU cold start. The
 * qualification object must be successful, CM3 must be held in reset and GX
 * collapsed. Success leaves CM3 running with GX still collapsed and the HFI
 * control channel untouched. The operation owns the firmware ITCM contents,
 * 15 boot registers, RSC/PDC table, interrupt masks and prepared queues until
 * Stop. Failure rolls all of them back before releasing memory. */
enum NativeA630GmuBootResult NativeA630GmuBootStart(
    struct NativeA630GmuBoot *boot,
    const struct NativeA630GmuBootConfig *config);

/* Completes the Linux legacy fw_start order by starting the HFI control
 * channel after the caller has brought GX and SPTPRAC online. On failure CM3
 * and all software-owned resources remain live so the caller can power GX
 * down before NativeA630GmuBootStop(). */
enum NativeA630GmuBootResult NativeA630GmuBootStartHfi(
    struct NativeA630GmuBoot *boot);

/* Disables HFI, returns CM3 to reset and restores every register and TCM word
 * before releasing the prepared memory. */
enum NativeA630GmuBootResult NativeA630GmuBootStop(
    struct NativeA630GmuBoot *boot);

#ifdef __cplusplus
}
#endif

#endif
