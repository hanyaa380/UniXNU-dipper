/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_GX_RAIL_H
#define NATIVE_A630_GX_RAIL_H

#include "NativeA630GmuBoot.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NativeA630GxDefaultPollBudget = 1000u,
    NativeA630GxOobPollMicroseconds = 100u,
    NativeA630GxSptpracPollMicroseconds = 1u,
    NativeA630GxPowerSettleMicroseconds = 1000u
};

enum NativeA630GxResult {
    NativeA630GxOk = 0,
    NativeA630GxNull,
    NativeA630GxProfile,
    NativeA630GxState,
    NativeA630GxIo,
    NativeA630GxWait,
    NativeA630GxReadback,
    NativeA630GxOob,
    NativeA630GxGxPower,
    NativeA630GxSptprac,
    NativeA630GxSlumber,
    NativeA630GxRestore
};

enum NativeA630GxPhase {
    NativeA630GxPhaseNone = 0,
    NativeA630GxPhaseValidate,
    NativeA630GxPhaseRegisters,
    NativeA630GxPhaseOob,
    NativeA630GxPhaseGxPower,
    NativeA630GxPhaseSptprac,
    NativeA630GxPhaseOn,
    NativeA630GxPhaseSlumber,
    NativeA630GxPhaseOff,
    NativeA630GxPhaseRestore
};

struct NativeA630GxRailConfig {
    const struct NativeA630Profile *profile;
    const struct NativeA630Io *io;
    const struct NativeA630GmuBoot *boot;
    void *wait_cookie;
    int (*wait_us)(void *cookie, uint32_t microseconds);
    unsigned poll_budget;
};

/* One GX/SPTPRAC power transaction. The object must outlive the transaction;
 * it is intentionally separate from the GMU boot object so rail rollback can
 * be tested and ordered before CM3 reset. */
struct NativeA630GxRail {
    struct NativeA630GxRailConfig config;
    uint32_t old_boot_slumber_option;
    uint32_t old_gx_vote;
    uint32_t old_mx_vote;
    uint32_t old_sptprac_control;
    uint32_t oob_info;
    uint32_t gx_alias;
    uint32_t gx_gdscr;
    uint32_t sptprac_status;
    uint32_t rpmh_power_state;
    enum NativeA630GxResult result;
    enum NativeA630GxPhase phase;
    bool attempted;
    bool registers_changed;
    bool active;
};

/* Runs the Linux A630 legacy fw_start rail sequence after CM3 firmware init:
 * BOOT_SLUMBER option 0, qualified gfx/mx vote indexes, BOOT_SLUMBER OOB ACK,
 * then SPTPRAC enable. HFI control must not be started yet. Any failure is
 * rolled back by requesting slumber before the caller resets CM3. */
enum NativeA630GxResult NativeA630GxRailStart(
    struct NativeA630GxRail *rail, const struct NativeA630GxRailConfig *config);

/* Reverses the transaction before CM3 reset: retention on, SPTPRAC disable,
 * BOOT_SLUMBER option 1, OOB request, then verification of RPMH power state
 * 0x0f and the direct GPUCC GX collapse state. Saved control registers are
 * restored only after GX is confirmed off. */
enum NativeA630GxResult NativeA630GxRailStop(struct NativeA630GxRail *rail);

#ifdef __cplusplus
}
#endif

#endif
