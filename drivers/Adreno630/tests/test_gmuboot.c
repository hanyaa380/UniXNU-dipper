/* SPDX-License-Identifier: MIT */
#include "NativeA630GmuBoot.h"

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
    GdscPowerOn = 1u << 31,
    GdscrSwCollapse = 1u << 0,
    Cm3ResetOffset = 0x5000u * 4u,
    FwInitOffset = 0x501cu * 4u,
    HfiStatusOffset = 0x5180u * 4u,
    HfiInitOffset = 0x5186u * 4u,
    PdcEnableOffset = 0x1140u * 4u,
    RsccBusyOffset = 0x23000u + 0x101u * 4u,
    HfiTableSizeOffset = 4u,
    HfiTableCountOffset = 16u,
    HfiQueueIovaOffset = 4u
};

alignas(4) static uint8_t gcc_window[0x1f0000];
alignas(4) static uint8_t gpu[0x40000];
alignas(4) static uint8_t gpucc[0x9000];
alignas(4) static uint8_t gmu_window[0x30000];
alignas(4) static uint8_t smmu[0x10000];
alignas(4) static uint8_t pdc[0x10000];
alignas(4) static uint8_t sequence[0x10000];
alignas(4) static uint8_t firmware[NativeA630GmuFirmwareBytes];
alignas(4) static uint8_t dma_block[0x10000];
static struct NativeA630Gmu qualification;
static bool fail_next_barrier;

struct Fixture {
    struct NativeA630GmuBoot *boot;
    bool answer_init;
    bool answer_hfi;
    bool refuse_memory;
    uint32_t prepares;
    uint32_t flushes;
    uint32_t releases;
};

static const struct NativeA630WindowView views[NativeA630WindowCount] = {
    [NativeA630WindowGcc] = { gcc_window, sizeof(gcc_window) },
    [NativeA630WindowGpu] = { gpu, sizeof(gpu) },
    [NativeA630WindowGpucc] = { gpucc, sizeof(gpucc) },
    [NativeA630WindowGmu] = { gmu_window, sizeof(gmu_window) },
    [NativeA630WindowSmmu] = { smmu, sizeof(smmu) },
    [NativeA630WindowPdc] = { pdc, sizeof(pdc) },
    [NativeA630WindowPdcSequence] = { sequence, sizeof(sequence) }
};

static uint32_t *
word(uint8_t *base, size_t offset)
{
    return (uint32_t *)(void *)(base + offset);
}

static int
prepare_memory(void *cookie, const struct NativeA630Profile *profile,
    struct NativeA630GmuMemory *memory)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->prepares++;
    if (fixture->refuse_memory || profile == NULL || memory == NULL) {
        return 1;
    }
    *memory = (struct NativeA630GmuMemory){
        .hfi = dma_block + 0x9000,
        .hfi_bytes = profile->gmu_hfi_bytes,
        .log = dma_block + 0x5000,
        .log_bytes = NativeA630GmuLogBytes
    };
    return 0;
}

static int
flush_memory(void *cookie, const volatile void *base, size_t bytes)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    (void)base;
    (void)bytes;
    fixture->flushes++;
    return 0;
}

static int
release_memory(void *cookie)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->releases++;
    return 0;
}

static int
fail_barrier_once(void *cookie)
{
    (void)cookie;
    if (!fail_next_barrier) {
        return 0;
    }
    fail_next_barrier = false;
    return 1;
}

static int
fake_wait(void *cookie, uint32_t microseconds)
{
    struct Fixture *fixture = (struct Fixture *)cookie;
    struct NativeA630GmuBoot *boot = fixture->boot;

    (void)microseconds;
    if (boot->phase == NativeA630GmuBootPhaseFirmwareInit &&
        fixture->answer_init) {
        *word(gmu_window, FwInitOffset) = boot->init_want;
    }
    if (boot->phase == NativeA630GmuBootPhaseHfi && fixture->answer_hfi) {
        *word(gmu_window, HfiStatusOffset) = 1u;
    }
    return 0;
}

static void
fill_firmware(void)
{
    static const uint8_t tail[] = { 211, 97, 102, 10 };

    memset(firmware, 0, sizeof(firmware));
    memcpy(firmware + sizeof(firmware) - sizeof(tail), tail, sizeof(tail));
}

static void
reset_hardware(void)
{
    memset(gcc_window, 0, sizeof(gcc_window));
    memset(gpu, 0, sizeof(gpu));
    memset(gpucc, 0, sizeof(gpucc));
    memset(gmu_window, 0x5a, sizeof(gmu_window));
    memset(smmu, 0, sizeof(smmu));
    memset(pdc, 0x3c, sizeof(pdc));
    memset(sequence, 0xc3, sizeof(sequence));
    memset(dma_block, 0, sizeof(dma_block));
    *word(gpucc, GpuccGxGdscr) = GdscrSwCollapse;
    *word(gmu_window, Cm3ResetOffset) = 1u;
    *word(gmu_window, RsccBusyOffset) = 0u;
    *word(pdc, PdcEnableOffset) = 1u;
    qualification = (struct NativeA630Gmu){};
}

static struct NativeA630GmuBootConfig
config_for(struct NativeA630Io *io, struct Fixture *fixture)
{
    return (struct NativeA630GmuBootConfig){
        .profile = &NativeA630DefaultProfile,
        .io = io,
        .qualification = &qualification,
        .firmware = firmware,
        .firmware_bytes = sizeof(firmware),
        .memory = {
            .cookie = fixture,
            .prepare = prepare_memory,
            .flush = flush_memory,
            .release = release_memory
        },
        .wait_cookie = fixture,
        .wait_us = fake_wait
    };
}

static void
qualify(const struct NativeA630Io *io)
{
    CHECK(NativeA630GmuQualify(&qualification, io, &NativeA630DefaultProfile,
        firmware, sizeof(firmware)) == NativeA630GmuOk);
}

static bool
programmed_state_restored(const uint8_t *before)
{
    if (*word(gmu_window, Cm3ResetOffset) !=
        *(const uint32_t *)(const void *)(before + Cm3ResetOffset) ||
        memcmp(gmu_window + NativeA630GmuItcmByteOffset,
        before + NativeA630GmuItcmByteOffset,
        NativeA630GmuFirmwareBytes) != 0) {
        return false;
    }
    for (uint32_t at = 0; at < NativeA630GmuBootRegisterCount; at++) {
        size_t offset = NativeA630GmuBootRegisters[at].word * 4u;

        if (*word(gmu_window, offset) !=
            *(const uint32_t *)(const void *)(before + offset)) {
            return false;
        }
    }
    return *word(gmu_window, HfiInitOffset) ==
        *(const uint32_t *)(const void *)(before + HfiInitOffset);
}

int
main(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct NativeA630GmuBoot boot = {};
    struct NativeA630GmuBootConfig config;
    struct Fixture fixture = {};
    int (*barrier)(void *);
    static uint8_t gmu_before[sizeof(gmu_window)];
    static uint8_t gpucc_before[sizeof(gpucc)];
    static uint8_t pdc_before[sizeof(pdc)];
    static uint8_t sequence_before[sizeof(sequence)];

    fill_firmware();
    reset_hardware();
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, views, &storage,
        &io) == 0);

    fixture.boot = &boot;
    config = config_for(&io, &fixture);
    CHECK(NativeA630GmuBootStart(NULL, &config) == NativeA630GmuBootNull);
    CHECK(NativeA630GmuBootStart(&boot, NULL) == NativeA630GmuBootNull);
    CHECK(NativeA630GmuBootStart(&boot, &config) == NativeA630GmuBootState);
    CHECK(NativeA630GmuBootStartHfi(NULL) == NativeA630GmuBootNull);
    CHECK(NativeA630GmuBootStartHfi(&boot) == NativeA630GmuBootState);

    qualify(&io);
    memcpy(gmu_before, gmu_window, sizeof(gmu_before));
    memcpy(gpucc_before, gpucc, sizeof(gpucc_before));
    memcpy(pdc_before, pdc, sizeof(pdc_before));
    memcpy(sequence_before, sequence, sizeof(sequence_before));
    fixture.answer_init = true;
    fixture.answer_hfi = false;
    boot = (struct NativeA630GmuBoot){};
    fixture.boot = &boot;
    config = config_for(&io, &fixture);
    CHECK(NativeA630GmuBootStart(&boot, &config) == NativeA630GmuBootOk);
    CHECK(boot.running && !boot.hfi_started &&
        boot.phase == NativeA630GmuBootPhaseGx);
    CHECK(fixture.prepares == 1 && fixture.flushes == 2 &&
        fixture.releases == 0);
    CHECK(*word(gmu_window, Cm3ResetOffset) == 0u);
    CHECK((*word(gmu_window, FwInitOffset) & boot.init_mask) ==
        boot.init_want);
    CHECK(*word(gmu_window, HfiInitOffset) ==
        *(const uint32_t *)(const void *)(gmu_before + HfiInitOffset));
    CHECK(*word(pdc, PdcEnableOffset) == 0x80000001u);
    CHECK(*word(dma_block, 0x9000u + HfiTableSizeOffset) ==
        NativeA630GmuHfiTableBytes +
        NativeA630GmuHfiQueueBytes * NativeA630GmuHfiQueueCount);
    CHECK(*word(dma_block, 0x9000u + HfiTableCountOffset) ==
        NativeA630GmuHfiQueueCount);
    CHECK(*word(dma_block, 0x9000u + NativeA630GmuHfiTableBytes +
        HfiQueueIovaOffset) == 0x6000a000u);
    CHECK(NativeA630GmuBootStartHfi(&boot) == NativeA630GmuBootHfi);
    CHECK(boot.running && !boot.hfi_started &&
        boot.phase == NativeA630GmuBootPhaseHfi &&
        boot.hfi_init_changed && fixture.releases == 0);
    CHECK(NativeA630GmuBootStop(&boot) == NativeA630GmuBootOk);
    CHECK(!boot.running && !boot.hfi_started && fixture.releases == 1);
    CHECK(programmed_state_restored(gmu_before));

    reset_hardware();
    qualify(&io);
    fixture = (struct Fixture){};
    fixture.boot = &boot;
    fixture.answer_init = true;
    fixture.answer_hfi = true;
    boot = (struct NativeA630GmuBoot){};
    fixture.boot = &boot;
    config = config_for(&io, &fixture);
    memcpy(gmu_before, gmu_window, sizeof(gmu_before));
    CHECK(NativeA630GmuBootStart(&boot, &config) == NativeA630GmuBootOk);
    CHECK(NativeA630GmuBootStartHfi(&boot) == NativeA630GmuBootOk);
    CHECK(boot.running && boot.hfi_started &&
        boot.phase == NativeA630GmuBootPhaseRunning);
    CHECK(*word(gmu_window, HfiInitOffset) == 1u);
    CHECK(NativeA630GmuBootStop(&boot) == NativeA630GmuBootOk);
    CHECK(!boot.running && !boot.hfi_started && fixture.releases == 1);
    CHECK(programmed_state_restored(gmu_before));
    CHECK(!memcmp(gpucc_before, gpucc, sizeof(gpucc_before)));
    CHECK(!memcmp(pdc_before, pdc, sizeof(pdc_before)));
    CHECK(!memcmp(sequence_before, sequence, sizeof(sequence_before)));
    CHECK(NativeA630GmuBootStop(&boot) == NativeA630GmuBootState);

    reset_hardware();
    qualify(&io);
    fixture = (struct Fixture){};
    fixture.boot = &boot;
    fixture.answer_init = true;
    boot = (struct NativeA630GmuBoot){};
    fixture.boot = &boot;
    config = config_for(&io, &fixture);
    memcpy(gmu_before, gmu_window, sizeof(gmu_before));
    CHECK(NativeA630GmuBootStart(&boot, &config) == NativeA630GmuBootOk);
    barrier = io.barrier;
    fail_next_barrier = true;
    io.barrier = fail_barrier_once;
    CHECK(NativeA630GmuBootStartHfi(&boot) == NativeA630GmuBootIo);
    CHECK(boot.running && boot.hfi_init_changed && !boot.hfi_started &&
        boot.phase == NativeA630GmuBootPhaseHfi);
    CHECK(*word(gmu_window, HfiInitOffset) == 1u);
    io.barrier = barrier;
    CHECK(NativeA630GmuBootStop(&boot) == NativeA630GmuBootOk);
    CHECK(!boot.running && !boot.hfi_started && fixture.releases == 1);
    CHECK(programmed_state_restored(gmu_before));

    reset_hardware();
    qualify(&io);
    fixture = (struct Fixture){};
    fixture.boot = &boot;
    fixture.answer_hfi = true;
    boot = (struct NativeA630GmuBoot){};
    fixture.boot = &boot;
    config = config_for(&io, &fixture);
    memcpy(gmu_before, gmu_window, sizeof(gmu_before));
    memcpy(pdc_before, pdc, sizeof(pdc_before));
    memcpy(sequence_before, sequence, sizeof(sequence_before));
    CHECK(NativeA630GmuBootStart(&boot, &config) == NativeA630GmuBootTimeout);
    CHECK(!boot.running && fixture.releases == 1);
    CHECK(*word(gmu_window, Cm3ResetOffset) == 1u);
    CHECK(programmed_state_restored(gmu_before));
    CHECK(!memcmp(pdc_before, pdc, sizeof(pdc_before)));
    CHECK(!memcmp(sequence_before, sequence, sizeof(sequence_before)));

    reset_hardware();
    qualify(&io);
    fixture = (struct Fixture){};
    fixture.boot = &boot;
    fixture.answer_init = true;
    boot = (struct NativeA630GmuBoot){};
    fixture.boot = &boot;
    config = config_for(&io, &fixture);
    CHECK(NativeA630GmuBootStart(&boot, &config) == NativeA630GmuBootOk);
    CHECK(NativeA630GmuBootStartHfi(&boot) == NativeA630GmuBootHfi);
    CHECK(boot.running && !boot.hfi_started &&
        boot.phase == NativeA630GmuBootPhaseHfi);
    CHECK(NativeA630GmuBootStop(&boot) == NativeA630GmuBootOk);
    CHECK(!boot.running && !boot.hfi_started && fixture.releases == 1);
    CHECK(*word(gmu_window, Cm3ResetOffset) == 1u);

    fixture = (struct Fixture){};
    fixture.boot = &boot;
    fixture.refuse_memory = true;
    boot = (struct NativeA630GmuBoot){};
    fixture.boot = &boot;
    config = config_for(&io, &fixture);
    CHECK(NativeA630GmuBootStart(&boot, &config) == NativeA630GmuBootMemory);
    CHECK(fixture.prepares == 1 && fixture.releases == 0 && !boot.running);

    puts("PASS: A630 legacy GMU cold start, HFI gate and rollback");
    return 0;
}
