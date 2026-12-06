/* SPDX-License-Identifier: MIT */
#include "NativeA630GxRail.h"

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
    GpuccGxGdscr = 0x100cu,
    GmuGxGdscrAlias = 0x9c03u * 4u,
    GmuBootSlumberOption = 0x23f8u * 4u,
    GmuGxVoteIndex = 0x23f9u * 4u,
    GmuMxVoteIndex = 0x23fau * 4u,
    GmuSptpracControl = 0x0081u * 4u,
    GmuSptpracStatus = 0x50d0u * 4u,
    GmuRpmhPowerState = 0x50ecu * 4u,
    G2hInterruptClr = 0x5191u * 4u,
    G2hInterruptInfo = 0x5192u * 4u,
    BootSlumberAck = 1u << 30,
    GdscPowerOn = 1u << 31,
    GdscrSwCollapse = 1u << 0,
    SptpracEnableValue = 0x778000u,
    SptpracDisableValue = 0x778001u
};

_Alignas(4) static uint8_t gcc_window[0x1f0000];
_Alignas(4) static uint8_t gpu[0x40000];
_Alignas(4) static uint8_t gpucc[0x9000];
_Alignas(4) static uint8_t gmu_window[0x30000];
_Alignas(4) static uint8_t smmu[0x10000];
_Alignas(4) static uint8_t pdc[0x10000];
_Alignas(4) static uint8_t sequence[0x10000];
static const struct NativeA630WindowView views[NativeA630WindowCount] = {
    [NativeA630WindowGcc] = { gcc_window, sizeof(gcc_window) },
    [NativeA630WindowGpu] = { gpu, sizeof(gpu) },
    [NativeA630WindowGpucc] = { gpucc, sizeof(gpucc) },
    [NativeA630WindowGmu] = { gmu_window, sizeof(gmu_window) },
    [NativeA630WindowSmmu] = { smmu, sizeof(smmu) },
    [NativeA630WindowPdc] = { pdc, sizeof(pdc) },
    [NativeA630WindowPdcSequence] = { sequence, sizeof(sequence) }
};

struct Fixture {
    struct NativeA630Io base_io;
    struct NativeA630GmuBoot boot;
    struct NativeA630GxRail *rail;
    bool start_ack;
    bool sptprac_on;
    bool poweroff_ack;
    bool poweroff_complete;
    unsigned waits;
};

static uint32_t *
word(uint8_t *base, size_t offset)
{
    return (uint32_t *)(void *)(base + offset);
}

static int
interrupt_read32(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint32_t *value)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    return fixture->base_io.read32(fixture->base_io.cookie, window, offset,
        value);
}

static int
interrupt_read64(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint64_t *value)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    return fixture->base_io.read64(fixture->base_io.cookie, window, offset,
        value);
}

static int
interrupt_write(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint32_t value)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    if (window == NativeA630WindowGmu && offset == G2hInterruptClr) {
        *word(gmu_window, offset) &= ~value;
        return 0;
    }
    return fixture->base_io.write32(fixture->base_io.cookie, window, offset,
        value);
}

static int
interrupt_write64(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint64_t value)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    return fixture->base_io.write64(fixture->base_io.cookie, window, offset,
        value);
}

static int
interrupt_barrier(void *cookie)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    return fixture->base_io.barrier(fixture->base_io.cookie);
}

static int
fake_wait(void *cookie, uint32_t microseconds)
{
    struct Fixture *fixture = (struct Fixture *)cookie;
    uint32_t option;
    uint32_t control;

    (void)microseconds;
    fixture->waits++;
    option = *word(gmu_window, GmuBootSlumberOption);
    control = *word(gmu_window, GmuSptpracControl);
    if (option == 0u) {
        if (fixture->start_ack) {
            *word(gmu_window, G2hInterruptInfo) |= BootSlumberAck;
        }
        *word(gmu_window, GmuGxGdscrAlias) = GdscPowerOn;
        *word(gpucc, GpuccGxGdscr) = GdscrSwCollapse;
    }
    if (control == SptpracEnableValue && fixture->sptprac_on) {
        *word(gmu_window, GmuSptpracStatus) = 0x28u;
    }
    if (control == SptpracDisableValue &&
        fixture->rail->phase == NativeA630GxPhaseSlumber) {
        *word(gmu_window, GmuSptpracStatus) = 0x04u;
    }
    if (option == 1u) {
        if (fixture->poweroff_ack) {
            *word(gmu_window, G2hInterruptInfo) |= BootSlumberAck;
        }
        if (fixture->poweroff_complete) {
            *word(gmu_window, GmuRpmhPowerState) = 0x0fu;
            *word(gmu_window, GmuGxGdscrAlias) = GdscrSwCollapse;
            *word(gpucc, GpuccGxGdscr) = GdscrSwCollapse;
        }
    }
    return 0;
}

static void
reset_hardware(struct Fixture *fixture)
{
    memset(gcc_window, 0, sizeof(gcc_window));
    memset(gpu, 0, sizeof(gpu));
    memset(gpucc, 0, sizeof(gpucc));
    memset(gmu_window, 0x5a, sizeof(gmu_window));
    memset(smmu, 0, sizeof(smmu));
    memset(pdc, 0, sizeof(pdc));
    memset(sequence, 0, sizeof(sequence));
    *word(gpucc, GpuccGxGdscr) = GdscrSwCollapse;
    *word(gmu_window, GmuGxGdscrAlias) = GdscrSwCollapse;
    *word(gmu_window, GmuBootSlumberOption) = 0x11111111u;
    *word(gmu_window, GmuGxVoteIndex) = 0x22222222u;
    *word(gmu_window, GmuMxVoteIndex) = 0x33333333u;
    *word(gmu_window, GmuSptpracControl) = 0x44444444u;
    *word(gmu_window, GmuSptpracStatus) = 0x5au;
    *word(gmu_window, GmuRpmhPowerState) = 0x5au;
    *word(gmu_window, G2hInterruptInfo) = 0u;
    fixture->boot = (struct NativeA630GmuBoot){
        .running = true,
        .phase = NativeA630GmuBootPhaseGx,
        .result = NativeA630GmuBootOk
    };
    fixture->start_ack = true;
    fixture->sptprac_on = true;
    fixture->poweroff_ack = true;
    fixture->poweroff_complete = true;
    fixture->waits = 0;
}

static struct NativeA630GxRailConfig
make_config(struct Fixture *fixture, struct NativeA630Io *io)
{
    return (struct NativeA630GxRailConfig){
        .profile = &NativeA630DefaultProfile,
        .io = io,
        .boot = &fixture->boot,
        .wait_cookie = fixture,
        .wait_us = fake_wait,
        .poll_budget = 8u
    };
}

int
main(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630GxRail rail = {};
    struct NativeA630GxRailConfig config;

    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, views, &storage,
        &io) == 0);
    fixture.base_io = io;
    io.cookie = &fixture;
    io.read32 = interrupt_read32;
    io.read64 = interrupt_read64;
    io.write32 = interrupt_write;
    io.write64 = interrupt_write64;
    io.barrier = interrupt_barrier;
    config = make_config(&fixture, &io);

    CHECK(NativeA630GxRailStart(NULL, &config) == NativeA630GxNull);
    CHECK(NativeA630GxRailStart(&rail, NULL) == NativeA630GxNull);

    reset_hardware(&fixture);
    fixture.boot.running = false;
    CHECK(NativeA630GxRailStart(&rail, &config) == NativeA630GxState);
    reset_hardware(&fixture);
    fixture.boot.hfi_started = true;
    CHECK(NativeA630GxRailStart(&rail, &config) == NativeA630GxState);
    reset_hardware(&fixture);
    *word(gpucc, GpuccGxGdscr) = GdscPowerOn;
    {
        enum NativeA630GxResult status = NativeA630GxRailStart(&rail, &config);

        if (status != NativeA630GxState) {
            fprintf(stderr, "GX precondition status=%d rail=%d boot=%d\n",
                (int)status, (int)rail.result, (int)fixture.boot.result);
        }
        CHECK(status == NativeA630GxState);
    }

    reset_hardware(&fixture);
    rail = (struct NativeA630GxRail){};
    fixture.rail = &rail;
    CHECK(NativeA630GxRailStart(&rail, &config) == NativeA630GxOk);
    CHECK(rail.attempted && rail.active &&
        rail.phase == NativeA630GxPhaseOn);
    CHECK(*word(gmu_window, GmuBootSlumberOption) == 0u);
    CHECK(*word(gmu_window, GmuGxVoteIndex) ==
        NativeA630GxVoteIndex);
    CHECK(*word(gmu_window, GmuMxVoteIndex) ==
        NativeA630MxVoteIndex);
    CHECK((*word(gmu_window, GmuSptpracStatus) & 0x38u) == 0x28u);
    CHECK((*word(gmu_window, GmuGxGdscrAlias) & GdscPowerOn) != 0u);
    CHECK(NativeA630GxRailStart(&rail, &config) == NativeA630GxState);
    {
        enum NativeA630GxResult status = NativeA630GxRailStop(&rail);

        if (status != NativeA630GxOk || rail.registers_changed) {
            fprintf(stderr, "GX stop status=%d changed=%d phase=%d\n",
                (int)status, (int)rail.registers_changed, (int)rail.phase);
        }
        CHECK(status == NativeA630GxOk);
    }
    CHECK(!rail.active && !rail.registers_changed &&
        rail.phase == NativeA630GxPhaseOff);
    CHECK(*word(gmu_window, GmuRpmhPowerState) == 0x0fu);
    CHECK((*word(gpucc, GpuccGxGdscr) &
        (GdscPowerOn | GdscrSwCollapse)) == GdscrSwCollapse);
    CHECK(*word(gmu_window, GmuBootSlumberOption) == 0x11111111u);
    CHECK(*word(gmu_window, GmuGxVoteIndex) == 0x22222222u);
    CHECK(*word(gmu_window, GmuMxVoteIndex) == 0x33333333u);
    CHECK(*word(gmu_window, GmuSptpracControl) == 0x44444444u);
    CHECK(NativeA630GxRailStop(&rail) == NativeA630GxOk);

    reset_hardware(&fixture);
    rail = (struct NativeA630GxRail){};
    fixture.rail = &rail;
    fixture.start_ack = false;
    CHECK(NativeA630GxRailStart(&rail, &config) == NativeA630GxOob);
    CHECK(rail.attempted && !rail.active && !rail.registers_changed);
    CHECK(*word(gmu_window, GmuBootSlumberOption) == 0x11111111u);

    reset_hardware(&fixture);
    rail = (struct NativeA630GxRail){};
    fixture.rail = &rail;
    fixture.sptprac_on = false;
    CHECK(NativeA630GxRailStart(&rail, &config) == NativeA630GxSptprac);
    CHECK(rail.attempted && !rail.active && !rail.registers_changed);
    CHECK((*word(gpucc, GpuccGxGdscr) &
        (GdscPowerOn | GdscrSwCollapse)) == GdscrSwCollapse);

    reset_hardware(&fixture);
    rail = (struct NativeA630GxRail){};
    fixture.rail = &rail;
    CHECK(NativeA630GxRailStart(&rail, &config) == NativeA630GxOk);
    fixture.poweroff_complete = false;
    CHECK(NativeA630GxRailStop(&rail) == NativeA630GxSlumber);
    CHECK(rail.active && rail.registers_changed);
    fixture.poweroff_complete = true;
    CHECK(NativeA630GxRailStop(&rail) == NativeA630GxOk);
    CHECK(!rail.active && !rail.registers_changed);

    puts("PASS: A630 GX BOOT_SLUMBER and SPTPRAC rail transaction");
    return 0;
}
