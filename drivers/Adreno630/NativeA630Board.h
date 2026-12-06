/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_BOARD_H
#define NATIVE_A630_BOARD_H

#include "NativeA630Io.h"
#include "NativeA630Profile.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Board results are deterministic so a boot log can identify the exact gate
 * that refused or stopped the sequence. */
enum NativeA630BoardResult {
    NativeA630BoardOk = 0,
    NativeA630BoardNull,
    NativeA630BoardProfile,
    NativeA630BoardWindow,
    NativeA630BoardWait,
    NativeA630BoardGccAhb,
    NativeA630BoardGccClock,
    NativeA630BoardCxPower,
    NativeA630BoardRcg,
    NativeA630BoardGpll0,
    NativeA630BoardVote,
    NativeA630BoardGmuClock,
    NativeA630BoardGmuCounter,
    NativeA630BoardState,
    NativeA630BoardRollback
};

enum NativeA630BoardStep {
    NativeA630BoardStepNone = 0,
    NativeA630BoardStepValidate = 1,
    NativeA630BoardStepGcc = 2,
    NativeA630BoardStepCx = 3,
    NativeA630BoardStepClocks = 4,
    NativeA630BoardStepGpll0 = 5,
    NativeA630BoardStepVote = 6,
    NativeA630BoardStepGmuClock = 7,
    NativeA630BoardStepGmuCounter = 8,
    NativeA630BoardStepReady = 9
};

/* Clock/power state saved before the first board write. The adapter restores
 * these values on failure and in NativeA630BoardQuiesce. The caller must have
 * stopped GMU firmware and GPU traffic before quiescing the board. */
struct NativeA630Board {
    struct NativeA630IoStorage io_storage;
    struct NativeA630Io io;
    void *wait_cookie;
    int (*wait_us)(void *cookie, uint32_t microseconds);
    enum NativeA630BoardResult result;
    enum NativeA630BoardStep step;
    bool reserved;
    bool quiesced;
    uint32_t apps_vote0;
    uint32_t memnoc;
    uint32_t snoc;
    uint32_t cx_gdscr;
    uint32_t gmu_rcg_cfg;
    uint32_t cx_gmu;
    uint32_t cxo;
};

/* Binds already-owned MMIO windows and enables the minimum SDM845 board
 * clocks needed to prove that the A630 GMU counter is running at 200 MHz.
 * It does not reset or boot the GMU, program the SMMU, or touch GPU state. */
enum NativeA630BoardResult NativeA630BoardReserve(struct NativeA630Board *board,
    const struct NativeA630Profile *profile,
    const struct NativeA630WindowView views[NativeA630WindowCount],
    int (*wait_us)(void *cookie, uint32_t microseconds), void *wait_cookie);

/* Restores every board clock/enable changed by reserve. Safe to call only
 * after GMU firmware and GPU command traffic have stopped. */
enum NativeA630BoardResult NativeA630BoardQuiesce(struct NativeA630Board *board);

#ifdef __cplusplus
}
#endif

#endif
