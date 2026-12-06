/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_LIFECYCLE_H
#define NATIVE_A630_LIFECYCLE_H

#include "NativeA630Bringup.h"
#include "NativeA630Board.h"
#include "NativeA630GmuBoot.h"
#include "NativeA630GxRail.h"
#include "NativeA630Hfi.h"
#include "NativeA630Smmu.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bridges board reserve, side-effect-free GMU qualification, the real legacy
 * GMU cold start, the exact GPU-stream SMMU context, and ordered teardown into
 * the official lifecycle. The structure and every object it points to must
 * outlive all board callbacks. */
struct NativeA630Lifecycle {
    struct NativeA630Board *board;
    struct NativeA630Gmu *gmu;
    struct NativeA630GmuBoot *gmu_boot;
    struct NativeA630GxRail *gx;
    struct NativeA630Hfi *hfi;
    struct NativeA630HfiConfig hfi_config;
    struct NativeA630Smmu *smmu;
    const struct NativeA630SmmuConfig *smmu_config;
    struct NativeA630GmuMemoryOps gmu_memory;
    const struct NativeA630Profile *profile;
    const struct NativeA630FirmwareImages *firmware;
    const struct NativeA630WindowView *views;
    void *wait_cookie;
    int (*wait_us)(void *cookie, uint32_t microseconds);
};

/* Fills all board callbacks. hfi_config supplies the HFI command data and
 * timing policy; the lifecycle replaces its profile, board IO, shared HFI view,
 * memory synchronization and wait callbacks at the exact post-cold-start
 * boundary. Returns zero only when every required object is present. */
int NativeA630LifecycleBoardOps(struct NativeA630Lifecycle *lifecycle,
    struct NativeA630BoardOps *ops);

#ifdef __cplusplus
}
#endif

#endif
