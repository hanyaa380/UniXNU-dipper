/* SPDX-License-Identifier: MIT */
#include "NativeA630Board.h"

#include <stddef.h>

enum {
    GccAppsVote0 = 0x52004u,
    GccGpuCfgAhb = 0x71004u,
    GccGpuMemnocGfx = 0x7100cu,
    GccGpuSnocDvmGfx = 0x71018u,
    GccGpll0Mode = 0x0000u,
    GccGpll0L = 0x0004u,
    GccGpll0User = 0x000cu,
    GccGpll0Frac = 0x0038u,

    GpuccCxGdscr = 0x106cu,
    GpuccCxGdscHwctrl = 0x1540u,
    GpuccCxGmuCbcr = 0x1098u,
    GpuccCxoCbcr = 0x109cu,
    GpuccGmuRcgCmd = 0x1120u,
    GpuccGmuRcgCfg = 0x1124u,

    GmuAoCounterLoWord = 0x5088u,
    GmuAoCounterHiWord = 0x5089u,

    CbcrEnable = 1u << 0,
    CbcrOff = 1u << 31,
    GdscPowerOn = 1u << 31,
    GdscrSwCollapse = 1u << 0,
    GdscrClkDisWaitMask = 0xfu << 12,
    GdscrClkDisWait8 = 8u << 12,
    RcgCmdUpdate = 1u << 0,
    RcgCmdRootEn = 1u << 1,
    RcgCmdRootOff = 1u << 31,
    CxGmuWakeSleep = (0xfu << 8) | (0xfu << 4),
    GmuRcg200MhzCfg = 0x602u,
    Gpll0Enable = 1u << 31,
    Gpll0VoteHalf = 1u << 16
};

static uint32_t
native_a630_gmu_word(uint32_t word)
{
    return word * 4u;
}

static enum NativeA630BoardResult
native_a630_read(struct NativeA630Board *board, enum NativeA630WindowKind window,
    uint32_t offset, uint32_t *value)
{
    return NativeA630IoRead32(&board->io, window, offset, value) == 0 ?
        NativeA630BoardOk : NativeA630BoardWindow;
}

static enum NativeA630BoardResult
native_a630_write(struct NativeA630Board *board, enum NativeA630WindowKind window,
    uint32_t offset, uint32_t value)
{
    return NativeA630IoWrite32(&board->io, window, offset, value) == 0 ?
        NativeA630BoardOk : NativeA630BoardWindow;
}

static enum NativeA630BoardResult
native_a630_wait(struct NativeA630Board *board, uint32_t microseconds)
{
    return board->wait_us(board->wait_cookie, microseconds) == 0 ?
        NativeA630BoardOk : NativeA630BoardWait;
}

static enum NativeA630BoardResult
native_a630_branch_enable(struct NativeA630Board *board,
    enum NativeA630WindowKind window, uint32_t offset)
{
    enum NativeA630BoardResult result;
    uint32_t value;

    if ((result = native_a630_read(board, window, offset, &value)) !=
        NativeA630BoardOk) {
        return result;
    }
    if ((result = native_a630_write(board, window, offset,
        value | CbcrEnable)) != NativeA630BoardOk) {
        return result;
    }
    for (uint32_t waited = 0; waited <= 1000; waited += 5) {
        if ((result = native_a630_read(board, window, offset, &value)) !=
            NativeA630BoardOk) {
            return result;
        }
        if ((value & CbcrOff) == 0) {
            return NativeA630BoardOk;
        }
        if ((result = native_a630_wait(board, 5)) != NativeA630BoardOk) {
            return result;
        }
    }
    return NativeA630BoardGccClock;
}

static enum NativeA630BoardResult
native_a630_wait_cx_power(struct NativeA630Board *board, bool on)
{
    enum NativeA630BoardResult result;
    uint32_t value;

    for (uint32_t waited = 0; waited <= 2000; waited += 10) {
        if ((result = native_a630_read(board, NativeA630WindowGpucc,
            GpuccCxGdscHwctrl, &value)) != NativeA630BoardOk) {
            return result;
        }
        if (((value & GdscPowerOn) != 0) == on) {
            return NativeA630BoardOk;
        }
        if ((result = native_a630_wait(board, 10)) != NativeA630BoardOk) {
            return result;
        }
    }
    return NativeA630BoardCxPower;
}

static enum NativeA630BoardResult
native_a630_wait_rcg(struct NativeA630Board *board)
{
    enum NativeA630BoardResult result;
    uint32_t command;

    for (uint32_t waited = 0; waited <= 1000; waited += 5) {
        if ((result = native_a630_read(board, NativeA630WindowGpucc,
            GpuccGmuRcgCmd, &command)) != NativeA630BoardOk) {
            return result;
        }
        if ((command & (RcgCmdUpdate | RcgCmdRootOff)) == 0) {
            return NativeA630BoardOk;
        }
        if ((result = native_a630_wait(board, 5)) != NativeA630BoardOk) {
            return result;
        }
    }
    return NativeA630BoardRcg;
}

static enum NativeA630BoardResult
native_a630_enable_cx(struct NativeA630Board *board)
{
    enum NativeA630BoardResult result;
    uint32_t value;

    if ((board->cx_gdscr & GdscPowerOn) != 0) {
        return NativeA630BoardOk;
    }
    value = (board->cx_gdscr & ~GdscrClkDisWaitMask) | GdscrClkDisWait8;
    if ((result = native_a630_write(board, NativeA630WindowGpucc,
        GpuccCxGdscr, value)) != NativeA630BoardOk) {
        return result;
    }
    if ((result = native_a630_read(board, NativeA630WindowGpucc,
        GpuccCxGdscr, &value)) != NativeA630BoardOk) {
        return result;
    }
    if ((result = native_a630_write(board, NativeA630WindowGpucc,
        GpuccCxGdscr, value & ~GdscrSwCollapse)) != NativeA630BoardOk) {
        return result;
    }
    if ((result = native_a630_wait(board, 1)) != NativeA630BoardOk) {
        return result;
    }
    return native_a630_wait_cx_power(board, true);
}

static enum NativeA630BoardResult
native_a630_rollback(struct NativeA630Board *board)
{
    enum NativeA630BoardResult result;
    enum NativeA630BoardResult first = NativeA630BoardOk;
    uint32_t value;

#define A630_TRY(expression) do { \
    result = (expression); \
    if (result != NativeA630BoardOk && first == NativeA630BoardOk) { \
        first = result; \
    } \
} while (0)

    A630_TRY(native_a630_write(board, NativeA630WindowGpucc,
        GpuccCxGmuCbcr, board->cx_gmu));
    A630_TRY(native_a630_write(board, NativeA630WindowGpucc,
        GpuccCxoCbcr, board->cxo));
    A630_TRY(native_a630_write(board, NativeA630WindowGpucc,
        GpuccGmuRcgCfg, board->gmu_rcg_cfg));

    A630_TRY(native_a630_read(board, NativeA630WindowGcc,
        GccGpuMemnocGfx, &value));
    A630_TRY(native_a630_write(board, NativeA630WindowGcc,
        GccGpuMemnocGfx,
        (value & ~CbcrEnable) | (board->memnoc & CbcrEnable)));
    A630_TRY(native_a630_read(board, NativeA630WindowGcc,
        GccGpuSnocDvmGfx, &value));
    A630_TRY(native_a630_write(board, NativeA630WindowGcc,
        GccGpuSnocDvmGfx,
        (value & ~CbcrEnable) | (board->snoc & CbcrEnable)));
    A630_TRY(native_a630_read(board, NativeA630WindowGcc,
        GccAppsVote0, &value));
    A630_TRY(native_a630_write(board, NativeA630WindowGcc,
        GccAppsVote0,
        (value & ~Gpll0VoteHalf) | (board->apps_vote0 & Gpll0VoteHalf)));
    A630_TRY(native_a630_write(board, NativeA630WindowGpucc,
        GpuccCxGdscr, board->cx_gdscr));
#undef A630_TRY

    board->reserved = false;
    board->quiesced = first == NativeA630BoardOk;
    return first;
}

static enum NativeA630BoardResult
native_a630_fail(struct NativeA630Board *board, enum NativeA630BoardResult result)
{
    enum NativeA630BoardResult rollback = native_a630_rollback(board);

    board->result = rollback == NativeA630BoardOk ? result :
        NativeA630BoardRollback;
    return board->result;
}

enum NativeA630BoardResult
NativeA630BoardReserve(struct NativeA630Board *board,
    const struct NativeA630Profile *profile,
    const struct NativeA630WindowView views[NativeA630WindowCount],
    int (*wait_us)(void *cookie, uint32_t microseconds), void *wait_cookie)
{
    enum NativeA630BoardResult result;
    uint32_t value;
    uint32_t command;
    uint32_t cfg;
    uint32_t gpll_mode;
    uint32_t gpll_l;
    uint32_t gpll_user;
    uint32_t gpll_frac;
    uint64_t hz;
    uint32_t counter_before;
    uint32_t counter_after;

    if (board == NULL || profile == NULL || views == NULL || wait_us == NULL) {
        return NativeA630BoardNull;
    }
    if (board->reserved) {
        return NativeA630BoardState;
    }

    board->result = NativeA630BoardOk;
    board->step = NativeA630BoardStepValidate;
    board->reserved = false;
    board->quiesced = false;
    board->wait_us = wait_us;
    board->wait_cookie = wait_cookie;
    if (NativeA630ValidateProfile(profile) != NativeA630ProfileOk) {
        board->result = NativeA630BoardProfile;
        return board->result;
    }
    if (NativeA630IoBind(profile, views, &board->io_storage,
        &board->io) != 0) {
        board->result = NativeA630BoardWindow;
        return board->result;
    }

    board->step = NativeA630BoardStepGcc;
    if ((result = native_a630_read(board, NativeA630WindowGcc,
        GccAppsVote0, &board->apps_vote0)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGcc,
        GccGpuCfgAhb, &value)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGcc,
        GccGpuMemnocGfx, &board->memnoc)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGcc,
        GccGpuSnocDvmGfx, &board->snoc)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGpucc,
        GpuccCxGdscr, &board->cx_gdscr)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGpucc,
        GpuccGmuRcgCfg, &board->gmu_rcg_cfg)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGpucc,
        GpuccCxGmuCbcr, &board->cx_gmu)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGpucc,
        GpuccCxoCbcr, &board->cxo)) != NativeA630BoardOk) {
        board->result = result;
        return result;
    }
    if ((value & CbcrOff) != 0) {
        board->result = NativeA630BoardGccAhb;
        return board->result;
    }

    board->step = NativeA630BoardStepCx;
    if ((result = native_a630_enable_cx(board)) != NativeA630BoardOk) {
        return native_a630_fail(board, result);
    }

    board->step = NativeA630BoardStepClocks;
    if ((result = native_a630_branch_enable(board, NativeA630WindowGcc,
        GccGpuMemnocGfx)) != NativeA630BoardOk ||
        (result = native_a630_branch_enable(board, NativeA630WindowGcc,
        GccGpuSnocDvmGfx)) != NativeA630BoardOk) {
        return native_a630_fail(board, NativeA630BoardGccClock);
    }

    cfg = board->gmu_rcg_cfg & ~0x1fu;
    if ((result = native_a630_write(board, NativeA630WindowGpucc,
        GpuccGmuRcgCfg, cfg)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGpucc,
        GpuccGmuRcgCmd, &command)) != NativeA630BoardOk ||
        (result = native_a630_write(board, NativeA630WindowGpucc,
        GpuccGmuRcgCmd, command | RcgCmdRootEn | RcgCmdUpdate)) !=
        NativeA630BoardOk) {
        return native_a630_fail(board, result);
    }
    if ((result = native_a630_wait_rcg(board)) != NativeA630BoardOk) {
        return native_a630_fail(board, result);
    }

    value = (board->cx_gmu & ~CxGmuWakeSleep) | CxGmuWakeSleep;
    if ((result = native_a630_write(board, NativeA630WindowGpucc,
        GpuccCxGmuCbcr, value)) != NativeA630BoardOk ||
        (result = native_a630_branch_enable(board, NativeA630WindowGpucc,
        GpuccCxoCbcr)) != NativeA630BoardOk ||
        (result = native_a630_branch_enable(board, NativeA630WindowGpucc,
        GpuccCxGmuCbcr)) != NativeA630BoardOk) {
        return native_a630_fail(board, NativeA630BoardGmuClock);
    }

    board->step = NativeA630BoardStepGpll0;
    if ((result = native_a630_read(board, NativeA630WindowGcc,
        GccGpll0Mode, &gpll_mode)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGcc,
        GccGpll0L, &gpll_l)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGcc,
        GccGpll0User, &gpll_user)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGcc,
        GccGpll0Frac, &gpll_frac)) != NativeA630BoardOk) {
        return native_a630_fail(board, result);
    }
    hz = 19200000ull * gpll_l + ((19200000ull * (gpll_frac & 0xffffu)) >> 16);
    if ((gpll_mode & Gpll0Enable) == 0 || hz < 599999000ull ||
        hz > 600001000ull || ((gpll_user >> 8) & 0xfu) != 1u) {
        return native_a630_fail(board, NativeA630BoardGpll0);
    }

    board->step = NativeA630BoardStepVote;
    if ((result = native_a630_read(board, NativeA630WindowGcc,
        GccAppsVote0, &value)) != NativeA630BoardOk ||
        (result = native_a630_write(board, NativeA630WindowGcc,
        GccAppsVote0, value | Gpll0VoteHalf)) != NativeA630BoardOk ||
        (result = native_a630_wait(board, 10)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGcc,
        GccAppsVote0, &value)) != NativeA630BoardOk) {
        return native_a630_fail(board, result == NativeA630BoardOk ?
            NativeA630BoardVote : result);
    }
    if ((value & Gpll0VoteHalf) == 0) {
        return native_a630_fail(board, NativeA630BoardVote);
    }

    board->step = NativeA630BoardStepGmuClock;
    cfg = (board->gmu_rcg_cfg & ~0x71fu) | GmuRcg200MhzCfg;
    if ((result = native_a630_write(board, NativeA630WindowGpucc,
        GpuccGmuRcgCfg, cfg)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGpucc,
        GpuccGmuRcgCmd, &command)) != NativeA630BoardOk ||
        (result = native_a630_write(board, NativeA630WindowGpucc,
        GpuccGmuRcgCmd, command | RcgCmdUpdate)) != NativeA630BoardOk ||
        (result = native_a630_wait_rcg(board)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGpucc,
        GpuccGmuRcgCfg, &value)) != NativeA630BoardOk) {
        return native_a630_fail(board, result);
    }
    if (value != cfg) {
        return native_a630_fail(board, NativeA630BoardGmuClock);
    }

    board->step = NativeA630BoardStepGmuCounter;
    if ((result = native_a630_read(board, NativeA630WindowGmu,
        native_a630_gmu_word(GmuAoCounterLoWord), &counter_before)) !=
        NativeA630BoardOk ||
        (result = native_a630_wait(board, 1000)) != NativeA630BoardOk ||
        (result = native_a630_read(board, NativeA630WindowGmu,
        native_a630_gmu_word(GmuAoCounterLoWord), &counter_after)) !=
        NativeA630BoardOk) {
        return native_a630_fail(board, result);
    }
    if (counter_after == counter_before) {
        return native_a630_fail(board, NativeA630BoardGmuCounter);
    }

    board->reserved = true;
    board->quiesced = false;
    board->step = NativeA630BoardStepReady;
    board->result = NativeA630BoardOk;
    return board->result;
}

enum NativeA630BoardResult
NativeA630BoardQuiesce(struct NativeA630Board *board)
{
    enum NativeA630BoardResult result;

    if (board == NULL) {
        return NativeA630BoardNull;
    }
    if (!board->reserved) {
        return board->quiesced ? NativeA630BoardOk : NativeA630BoardState;
    }
    result = native_a630_rollback(board);
    board->step = NativeA630BoardStepNone;
    board->result = result;
    return result;
}
