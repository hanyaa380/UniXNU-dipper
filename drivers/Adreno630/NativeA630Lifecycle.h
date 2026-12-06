/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_LIFECYCLE_H
#define NATIVE_A630_LIFECYCLE_H

#include "NativeA630Bringup.h"
#include "NativeA630Board.h"
#include "NativeA630GmuBoot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bridges board reserve, side-effect-free GMU qualification, the real legacy
 * GMU cold start, and ordered teardown into the official lifecycle. GPU-stream
 * SMMU programming remains injected until that independent port lands. The
 * structure and every object it points to must outlive all board callbacks. */
struct NativeA630Lifecycle {
    struct NativeA630Board *board;
    struct NativeA630Gmu *gmu;
    struct NativeA630GmuBoot *gmu_boot;
    struct NativeA630GmuMemoryOps gmu_memory;
    const struct NativeA630Profile *profile;
    const struct NativeA630FirmwareImages *firmware;
    const struct NativeA630WindowView *views;
    void *wait_cookie;
    int (*wait_us)(void *cookie, uint32_t microseconds);
    void *smmu_cookie;
    int (*program_smmu)(void *cookie);
};

/* Fills all four board callbacks. Returns zero only when every required object
 * and callback is present. The returned cookie is the lifecycle itself. */
int NativeA630LifecycleBoardOps(struct NativeA630Lifecycle *lifecycle,
    struct NativeA630BoardOps *ops);

#ifdef __cplusplus
}
#endif

#endif
