/* SPDX-License-Identifier: MIT */
#include "NativeA630Board.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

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
    GmuCounterLo = 0x5088u * 4u,
    CbcrEnable = 1u << 0,
    CbcrOff = 1u << 31,
    GdscPowerOn = 1u << 31,
    GdscrSwCollapse = 1u << 0,
    RcgCmdUpdate = 1u << 0,
    RcgCmdRootOff = 1u << 31
};

alignas(4) static uint8_t gcc_window[0x1f0000];
alignas(4) static uint8_t gpu[0x40000];
alignas(4) static uint8_t gpucc[0x9000];
alignas(4) static uint8_t gmu[0x30000];
alignas(4) static uint8_t smmu[0x10000];
alignas(4) static uint8_t pdc[0x10000];
alignas(4) static uint8_t sequence[0x10000];

struct Fixture {
    uint32_t *gcc;
    uint32_t *gpucc;
    uint32_t *gmu;
    bool advance_counter;
    bool wake_branches;
    bool complete_rcg;
    unsigned waits;
};

static uint32_t *
at(uint8_t *base, uint32_t offset)
{
    return (uint32_t *)(void *)(base + offset);
}

static int
fake_wait(void *cookie, uint32_t microseconds)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    (void)microseconds;
    fixture->waits++;
    if (fixture->wake_branches) {
        fixture->gcc[GccGpuMemnocGfx / 4] &= ~CbcrOff;
        fixture->gcc[GccGpuSnocDvmGfx / 4] &= ~CbcrOff;
        fixture->gpucc[GpuccCxoCbcr / 4] &= ~CbcrOff;
        fixture->gpucc[GpuccCxGmuCbcr / 4] &= ~CbcrOff;
    }
    if ((fixture->gpucc[GpuccCxGdscr / 4] & GdscrSwCollapse) == 0) {
        fixture->gpucc[GpuccCxGdscHwctrl / 4] |= GdscPowerOn;
    }
    if (fixture->complete_rcg) {
        fixture->gpucc[GpuccGmuRcgCmd / 4] &= ~(RcgCmdUpdate | RcgCmdRootOff);
    }
    if (fixture->advance_counter) {
        fixture->gmu[GmuCounterLo / 4]++;
    }
    return 0;
}

static void
reset_hardware(struct Fixture *fixture)
{
    memset(gcc_window, 0, sizeof(gcc_window));
    memset(gpu, 0, sizeof(gpu));
    memset(gpucc, 0, sizeof(gpucc));
    memset(gmu, 0, sizeof(gmu));
    memset(smmu, 0, sizeof(smmu));
    memset(pdc, 0, sizeof(pdc));
    memset(sequence, 0, sizeof(sequence));
    fixture->gcc = at(gcc_window, 0);
    fixture->gpucc = at(gpucc, 0);
    fixture->gmu = at(gmu, 0);
    fixture->advance_counter = true;
    fixture->wake_branches = true;
    fixture->complete_rcg = true;
    fixture->waits = 0;

    fixture->gcc[GccAppsVote0 / 4] = (1u << 15) | (1u << 16);
    fixture->gcc[GccGpuCfgAhb / 4] = CbcrEnable;
    fixture->gcc[GccGpuMemnocGfx / 4] = CbcrOff;
    fixture->gcc[GccGpuSnocDvmGfx / 4] = CbcrOff;
    fixture->gcc[GccGpll0Mode / 4] = 1u << 31;
    fixture->gcc[GccGpll0L / 4] = 31u;
    fixture->gcc[GccGpll0Frac / 4] = 0x4000u;
    fixture->gcc[GccGpll0User / 4] = 1u << 8;
    fixture->gpucc[GpuccCxGdscr / 4] = GdscrSwCollapse;
    fixture->gpucc[GpuccCxGmuCbcr / 4] = CbcrOff;
    fixture->gpucc[GpuccCxoCbcr / 4] = CbcrOff;
    fixture->gmu[GmuCounterLo / 4] = 0x12340000u;
}

static const struct NativeA630WindowView views[NativeA630WindowCount] = {
    [NativeA630WindowGcc] = { gcc_window, sizeof(gcc_window) },
    [NativeA630WindowGpu] = { gpu, sizeof(gpu) },
    [NativeA630WindowGpucc] = { gpucc, sizeof(gpucc) },
    [NativeA630WindowGmu] = { gmu, sizeof(gmu) },
    [NativeA630WindowSmmu] = { smmu, sizeof(smmu) },
    [NativeA630WindowPdc] = { pdc, sizeof(pdc) },
    [NativeA630WindowPdcSequence] = { sequence, sizeof(sequence) }
};

int
main(void)
{
    struct Fixture fixture = {};
    struct NativeA630Board board = {};
    struct NativeA630WindowView bad[NativeA630WindowCount];
    uint32_t before_memnoc;
    uint32_t before_snoc;
    uint32_t before_cx_gmu;
    uint32_t before_cxo;
    uint32_t before_gdscr;
    uint32_t before_vote;

    reset_hardware(&fixture);
    CHECK(NativeA630BoardReserve(NULL, &NativeA630DefaultProfile, views,
        fake_wait, &fixture) == NativeA630BoardNull);
    CHECK(NativeA630BoardReserve(&board, NULL, views, fake_wait,
        &fixture) == NativeA630BoardNull);
    CHECK(NativeA630BoardReserve(&board, &NativeA630DefaultProfile, views,
        NULL, &fixture) == NativeA630BoardNull);

    for (size_t index = 0; index < NativeA630WindowCount; index++) {
        bad[index] = views[index];
    }
    bad[NativeA630WindowGmu].base = NULL;
    CHECK(NativeA630BoardReserve(&board, &NativeA630DefaultProfile, bad,
        fake_wait, &fixture) == NativeA630BoardWindow);

    board = (struct NativeA630Board){};
    fixture.gcc[GccGpuCfgAhb / 4] |= CbcrOff;
    CHECK(NativeA630BoardReserve(&board, &NativeA630DefaultProfile, views,
        fake_wait, &fixture) == NativeA630BoardGccAhb);
    CHECK(!board.reserved);

    reset_hardware(&fixture);
    fixture.wake_branches = false;
    board = (struct NativeA630Board){};
    CHECK(NativeA630BoardReserve(&board, &NativeA630DefaultProfile, views,
        fake_wait, &fixture) == NativeA630BoardGccClock);
    CHECK(!board.reserved && board.quiesced);

    reset_hardware(&fixture);
    fixture.gcc[GccGpll0L / 4] = 30;
    before_memnoc = fixture.gcc[GccGpuMemnocGfx / 4];
    before_snoc = fixture.gcc[GccGpuSnocDvmGfx / 4];
    before_cx_gmu = fixture.gpucc[GpuccCxGmuCbcr / 4];
    before_cxo = fixture.gpucc[GpuccCxoCbcr / 4];
    before_gdscr = fixture.gpucc[GpuccCxGdscr / 4];
    before_vote = fixture.gcc[GccAppsVote0 / 4];
    board = (struct NativeA630Board){};
    CHECK(NativeA630BoardReserve(&board, &NativeA630DefaultProfile, views,
        fake_wait, &fixture) == NativeA630BoardGpll0);
    CHECK(!board.reserved && board.quiesced);
    CHECK((fixture.gcc[GccGpuMemnocGfx / 4] & CbcrEnable) ==
        (before_memnoc & CbcrEnable));
    CHECK((fixture.gcc[GccGpuSnocDvmGfx / 4] & CbcrEnable) ==
        (before_snoc & CbcrEnable));
    CHECK((fixture.gpucc[GpuccCxGmuCbcr / 4] & CbcrEnable) ==
        (before_cx_gmu & CbcrEnable));
    CHECK((fixture.gpucc[GpuccCxoCbcr / 4] & CbcrEnable) ==
        (before_cxo & CbcrEnable));
    CHECK(fixture.gpucc[GpuccCxGdscr / 4] == before_gdscr);
    CHECK(fixture.gcc[GccAppsVote0 / 4] == before_vote);

    reset_hardware(&fixture);
    fixture.advance_counter = false;
    board = (struct NativeA630Board){};
    CHECK(NativeA630BoardReserve(&board, &NativeA630DefaultProfile, views,
        fake_wait, &fixture) == NativeA630BoardGmuCounter);
    CHECK(!board.reserved && board.quiesced);

    reset_hardware(&fixture);
    before_memnoc = fixture.gcc[GccGpuMemnocGfx / 4];
    before_snoc = fixture.gcc[GccGpuSnocDvmGfx / 4];
    before_cx_gmu = fixture.gpucc[GpuccCxGmuCbcr / 4];
    before_cxo = fixture.gpucc[GpuccCxoCbcr / 4];
    before_gdscr = fixture.gpucc[GpuccCxGdscr / 4];
    before_vote = fixture.gcc[GccAppsVote0 / 4];
    board = (struct NativeA630Board){};
    CHECK(NativeA630BoardReserve(&board, &NativeA630DefaultProfile, views,
        fake_wait, &fixture) == NativeA630BoardOk);
    CHECK(board.reserved && !board.quiesced);
    CHECK(board.step == NativeA630BoardStepReady);
    CHECK(!(fixture.gcc[GccGpuMemnocGfx / 4] & CbcrOff));
    CHECK(!(fixture.gcc[GccGpuSnocDvmGfx / 4] & CbcrOff));
    CHECK(!(fixture.gpucc[GpuccCxoCbcr / 4] & CbcrOff));
    CHECK(!(fixture.gpucc[GpuccCxGmuCbcr / 4] & CbcrOff));
    CHECK((fixture.gpucc[GpuccCxGdscHwctrl / 4] & GdscPowerOn) != 0);
    CHECK(fixture.gcc[GccAppsVote0 / 4] & (1u << 16));
    CHECK((fixture.gpucc[GpuccGmuRcgCfg / 4] & 0x71fu) == 0x602u);
    CHECK(NativeA630BoardReserve(&board, &NativeA630DefaultProfile, views,
        fake_wait, &fixture) == NativeA630BoardState);
    CHECK(NativeA630BoardQuiesce(&board) == NativeA630BoardOk);
    CHECK(!board.reserved && board.quiesced);
    CHECK((fixture.gcc[GccGpuMemnocGfx / 4] & CbcrEnable) ==
        (before_memnoc & CbcrEnable));
    CHECK((fixture.gcc[GccGpuSnocDvmGfx / 4] & CbcrEnable) ==
        (before_snoc & CbcrEnable));
    CHECK((fixture.gpucc[GpuccCxGmuCbcr / 4] & CbcrEnable) ==
        (before_cx_gmu & CbcrEnable));
    CHECK((fixture.gpucc[GpuccCxoCbcr / 4] & CbcrEnable) ==
        (before_cxo & CbcrEnable));
    CHECK(fixture.gpucc[GpuccCxGdscr / 4] == before_gdscr);
    CHECK(fixture.gcc[GccAppsVote0 / 4] == before_vote);
    CHECK(NativeA630BoardQuiesce(&board) == NativeA630BoardOk);
    CHECK(NativeA630BoardQuiesce(NULL) == NativeA630BoardNull);

    puts("PASS: A630 board clock/power reserve, proof and rollback");
    return 0;
}
