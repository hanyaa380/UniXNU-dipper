/* SPDX-License-Identifier: MIT */
#include "NativeA630Rsc.h"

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
    Cm3ResetWord = 0x5000u,
    RsccSequenceBusyWord = 0x23000u + 0x101u * 4u,
    PdcEnableWord = 0x1140u,
    PdcEnable = 1u << 0
};

alignas(4) static uint8_t gcc_window[0x1f0000];
alignas(4) static uint8_t gpu[0x40000];
alignas(4) static uint8_t gpucc[0x9000];
alignas(4) static uint8_t gmu_window[0x30000];
alignas(4) static uint8_t smmu[0x10000];
alignas(4) static uint8_t pdc[0x10000];
alignas(4) static uint8_t sequence[0x10000];

static const struct NativeA630WindowView views[NativeA630WindowCount] = {
    [NativeA630WindowGcc] = { gcc_window, sizeof(gcc_window) },
    [NativeA630WindowGpu] = { gpu, sizeof(gpu) },
    [NativeA630WindowGpucc] = { gpucc, sizeof(gpucc) },
    [NativeA630WindowGmu] = { gmu_window, sizeof(gmu_window) },
    [NativeA630WindowSmmu] = { smmu, sizeof(smmu) },
    [NativeA630WindowPdc] = { pdc, sizeof(pdc) },
    [NativeA630WindowPdcSequence] = { sequence, sizeof(sequence) }
};

struct FaultWrite {
    const struct NativeA630Io *base;
    size_t offset;
    bool fired;
};

static uint32_t *
word(uint8_t *base, size_t offset)
{
    return (uint32_t *)(void *)(base + offset);
}

static int
fault_write(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint32_t value)
{
    struct FaultWrite *fault = (struct FaultWrite *)cookie;

    if (!fault->fired && window == NativeA630WindowGmu &&
        offset == fault->offset) {
        fault->fired = true;
        return 1;
    }
    return NativeA630IoWrite32(fault->base, window, offset, value);
}

static int
fault_read(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint32_t *value)
{
    const struct FaultWrite *fault = (const struct FaultWrite *)cookie;

    return NativeA630IoRead32(fault->base, window, offset, value);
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
    *word(gmu_window, Cm3ResetWord * 4u) = 1u;
    *word(gmu_window, RsccSequenceBusyWord) = 0u;
    *word(pdc, PdcEnableWord * 4u) = PdcEnable;
}

static bool
unchanged(const uint8_t *before, const uint8_t *after, size_t bytes)
{
    return memcmp(before, after, bytes) == 0;
}

int
main(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct NativeA630Rsc rsc = {};
    static uint8_t gmu_before[sizeof(gmu_window)];
    static uint8_t pdc_before[sizeof(pdc)];
    static uint8_t sequence_before[sizeof(sequence)];

    reset_hardware();
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, views, &storage,
        &io) == 0);

    CHECK(NativeA630RscProgram(NULL, &io, &NativeA630DefaultProfile) ==
        NativeA630RscNull);
    CHECK(NativeA630RscProgram(&rsc, NULL, &NativeA630DefaultProfile) ==
        NativeA630RscNull);
    CHECK(NativeA630RscProgram(&rsc, &io, NULL) == NativeA630RscNull);

    *word(gmu_window, RsccSequenceBusyWord) = 1u;
    {
        enum NativeA630RscResult status = NativeA630RscProgram(&rsc, &io,
            &NativeA630DefaultProfile);

        if (status != NativeA630RscPrecondition) {
            fprintf(stderr, "busy precondition returned %d\n", (int)status);
        }
        CHECK(status == NativeA630RscPrecondition);
    }
    CHECK(!rsc.programmed);
    *word(gmu_window, RsccSequenceBusyWord) = 0u;

    memcpy(gmu_before, gmu_window, sizeof(gmu_before));
    memcpy(pdc_before, pdc, sizeof(pdc_before));
    memcpy(sequence_before, sequence, sizeof(sequence_before));
    CHECK(NativeA630RscProgram(&rsc, &io, &NativeA630DefaultProfile) ==
        NativeA630RscOk);
    CHECK(rsc.programmed && !rsc.restored);
    CHECK(rsc.written == NativeA630RscEntryCount);
    CHECK(*word(pdc, PdcEnableWord * 4u) == 0x80000001u);
    CHECK(*word(sequence, 0) == 0xfebea1e1u);
    CHECK(*word(gmu_window, 0x23000u + 0x0184u * 4u) == 0x0020e8a8u);
    CHECK(NativeA630RscRestore(&rsc, &io, &NativeA630DefaultProfile) ==
        NativeA630RscOk);
    CHECK(!rsc.programmed && rsc.restored && rsc.restore_mismatches == 0);
    CHECK(unchanged(gmu_before, gmu_window, sizeof(gmu_before)));
    CHECK(unchanged(pdc_before, pdc, sizeof(pdc_before)));
    CHECK(unchanged(sequence_before, sequence, sizeof(sequence_before)));

    reset_hardware();
    memcpy(gmu_before, gmu_window, sizeof(gmu_before));
    memcpy(pdc_before, pdc, sizeof(pdc_before));
    memcpy(sequence_before, sequence, sizeof(sequence_before));
    if (*word(gmu_window, Cm3ResetWord * 4u) != 1u ||
        *word(gmu_window, RsccSequenceBusyWord) != 0u ||
        *word(pdc, PdcEnableWord * 4u) != PdcEnable) {
        fprintf(stderr, "fault fixture: reset=%u busy=%u enable=%#x\n",
            *word(gmu_window, Cm3ResetWord * 4u),
            *word(gmu_window, RsccSequenceBusyWord),
            *word(pdc, PdcEnableWord * 4u));
    }
    {
        struct FaultWrite fault = {
            &io, 0x23000u + 0x0182u * 4u, false
        };
        struct NativeA630Io faulty = io;

        faulty.cookie = &fault;
        faulty.read32 = fault_read;
        faulty.write32 = fault_write;
        {
            enum NativeA630RscResult status = NativeA630RscProgram(&rsc,
                &faulty, &NativeA630DefaultProfile);

            if (status != NativeA630RscIo) {
                fprintf(stderr, "fault injection returned %d fired=%u\n",
                    (int)status, fault.fired);
            }
            CHECK(status == NativeA630RscIo);
        }
        CHECK(fault.fired && !rsc.programmed && rsc.restored);
    }
    CHECK(unchanged(gmu_before, gmu_window, sizeof(gmu_before)));
    CHECK(unchanged(pdc_before, pdc, sizeof(pdc_before)));
    CHECK(unchanged(sequence_before, sequence, sizeof(sequence_before)));

    puts("PASS: A630 RSC/PDC table programming and rollback");
    return 0;
}
