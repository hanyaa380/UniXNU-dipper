/* SPDX-License-Identifier: MIT */
#include "NativeA630Gmu.h"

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
    GmuResetOffset = 0x5000u * 4u
};

alignas(4) static uint8_t gcc_window[0x1f0000];
alignas(4) static uint8_t gpu[0x40000];
alignas(4) static uint8_t gpucc[0x9000];
alignas(4) static uint8_t gmu_window[0x30000];
alignas(4) static uint8_t smmu[0x10000];
alignas(4) static uint8_t pdc[0x10000];
alignas(4) static uint8_t sequence[0x10000];
alignas(4) static uint8_t firmware[NativeA630GmuFirmwareBytes];
static struct NativeA630Gmu gmu_state;

struct FaultRead {
    const struct NativeA630Io *base;
    uint32_t offset;
    bool fired;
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
word(uint8_t *base, uint32_t offset)
{
    return (uint32_t *)(void *)(base + offset);
}

static int
fault_read(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint32_t *value)
{
    struct FaultRead *fault = (struct FaultRead *)cookie;

    if (!fault->fired && gmu_state.phase == NativeA630GmuPhaseBootRegisters &&
        window == NativeA630WindowGmu && offset == fault->offset) {
        fault->fired = true;
        return 1;
    }
    return NativeA630IoRead32(fault->base, window, offset, value);
}

static int
fault_write(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint32_t value)
{
    const struct FaultRead *fault = (const struct FaultRead *)cookie;

    return NativeA630IoWrite32(fault->base, window, offset, value);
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
    memset(gmu_window, 0x5a, sizeof(gmu_window));
    memset(gpucc, 0, sizeof(gpucc));
    memset(smmu, 0, sizeof(smmu));
    memset(pdc, 0, sizeof(pdc));
    memset(sequence, 0, sizeof(sequence));
    *word(gpucc, GpuccGxGdscr) = GdscrSwCollapse;
    *word(gmu_window, GmuResetOffset) = 1u;
}

int
main(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    uint8_t itcm_before[NativeA630GmuFirmwareBytes];
    uint32_t boot_before[NativeA630GmuBootRegisterCount];
    static const uint32_t boot_words[NativeA630GmuBootRegisterCount] = {
        0x51ccu, 0x501cu, 0x5001u, 0x5185u, 0x5184u, 0x9311u,
        0x502du, 0x5182u, 0x5100u, 0x4c0fu, 0x4c00u, 0x4c01u,
        0x50c0u, 0x50e8u, 0x5101u
    };

    fill_firmware();
    reset_hardware();
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, views, &storage,
        &io) == 0);
    memcpy(itcm_before, gmu_window + NativeA630GmuItcmByteOffset,
        sizeof(itcm_before));
    for (uint32_t at = 0; at < NativeA630GmuBootRegisterCount; at++) {
        boot_before[at] = *word(gmu_window, boot_words[at] * 4u);
    }

    CHECK(NativeA630GmuQualify(NULL, &io, &NativeA630DefaultProfile,
        firmware, sizeof(firmware)) == NativeA630GmuNull);
    CHECK(NativeA630GmuQualify(&gmu_state, NULL, &NativeA630DefaultProfile,
        firmware, sizeof(firmware)) == NativeA630GmuNull);
    CHECK(NativeA630GmuQualify(&gmu_state, &io, NULL, firmware,
        sizeof(firmware)) == NativeA630GmuNull);
    CHECK(NativeA630GmuQualify(&gmu_state, &io, &NativeA630DefaultProfile,
        NULL, sizeof(firmware)) == NativeA630GmuNull);
    CHECK(NativeA630GmuQualify(&gmu_state, &io, &NativeA630DefaultProfile,
        firmware, sizeof(firmware) - 1u) == NativeA630GmuFirmware);

    reset_hardware();
    *word(gmu_window, GmuResetOffset) = 0;
    CHECK(NativeA630GmuQualify(&gmu_state, &io, &NativeA630DefaultProfile,
        firmware, sizeof(firmware)) == NativeA630GmuPrecondition);
    CHECK(gmu_state.reset_before == 0);

    reset_hardware();
    *word(gpucc, GpuccGxGdscr) = GdscPowerOn | GdscrSwCollapse;
    CHECK(NativeA630GmuQualify(&gmu_state, &io, &NativeA630DefaultProfile,
        firmware, sizeof(firmware)) == NativeA630GmuPrecondition);

    reset_hardware();
    memcpy(itcm_before, gmu_window + NativeA630GmuItcmByteOffset,
        sizeof(itcm_before));
    for (uint32_t at = 0; at < NativeA630GmuBootRegisterCount; at++) {
        boot_before[at] = *word(gmu_window, boot_words[at] * 4u);
    }
    CHECK(NativeA630GmuQualify(&gmu_state, &io, &NativeA630DefaultProfile,
        firmware, sizeof(firmware)) == NativeA630GmuOk);
    CHECK(gmu_state.qualified && gmu_state.phase == NativeA630GmuPhaseReady);
    CHECK(gmu_state.firmware_words == NativeA630GmuFirmwareWords);
    CHECK(gmu_state.boot_registers == NativeA630GmuBootRegisterCount);
    CHECK(gmu_state.itcm_backed_up == NativeA630GmuFirmwareWords);
    CHECK(gmu_state.boot_backed_up == NativeA630GmuBootRegisterCount);
    CHECK(gmu_state.mismatches == 0);
    CHECK(*word(gmu_window, GmuResetOffset) == 1u);
    CHECK(!memcmp(gmu_window + NativeA630GmuItcmByteOffset, itcm_before,
        sizeof(itcm_before)));
    for (uint32_t at = 0; at < NativeA630GmuBootRegisterCount; at++) {
        CHECK(*word(gmu_window, boot_words[at] * 4u) == boot_before[at]);
    }

    reset_hardware();
    memcpy(itcm_before, gmu_window + NativeA630GmuItcmByteOffset,
        sizeof(itcm_before));
    for (uint32_t at = 0; at < NativeA630GmuBootRegisterCount; at++) {
        boot_before[at] = *word(gmu_window, boot_words[at] * 4u);
    }
    {
        struct NativeA630Io faulty = io;
        struct FaultRead fault = { &io, 0x51ccu * 4u, false };

        faulty.cookie = &fault;
        faulty.read32 = fault_read;
        faulty.write32 = fault_write;
        CHECK(NativeA630GmuQualify(&gmu_state, &faulty,
            &NativeA630DefaultProfile, firmware, sizeof(firmware)) ==
            NativeA630GmuIo);
        CHECK(fault.fired && !gmu_state.qualified);
        CHECK(*word(gmu_window, GmuResetOffset) == 1u);
        CHECK(!memcmp(gmu_window + NativeA630GmuItcmByteOffset, itcm_before,
            sizeof(itcm_before)));
        for (uint32_t at = 0; at < NativeA630GmuBootRegisterCount; at++) {
            CHECK(*word(gmu_window, boot_words[at] * 4u) == boot_before[at]);
        }
    }

    puts("PASS: A630 legacy GMU firmware and boot-register qualification");
    return 0;
}
