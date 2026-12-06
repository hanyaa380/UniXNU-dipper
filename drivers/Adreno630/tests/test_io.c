/* SPDX-License-Identifier: MIT */
#include "NativeA630Io.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

alignas(4) static uint8_t gcc_window[0x1f0000];
alignas(4) static uint8_t gpu[0x40000];
alignas(4) static uint8_t gpucc[0x9000];
alignas(4) static uint8_t gmu[0x30000];
alignas(8) static uint8_t smmu[0x10000];
alignas(4) static uint8_t pdc[0x10000];
alignas(4) static uint8_t sequence[0x10000];

int
main(void)
{
    const struct NativeA630WindowView views[NativeA630WindowCount] = {
        [NativeA630WindowGcc] = { gcc_window, sizeof(gcc_window) },
        [NativeA630WindowGpu] = { gpu, sizeof(gpu) },
        [NativeA630WindowGpucc] = { gpucc, sizeof(gpucc) },
        [NativeA630WindowGmu] = { gmu, sizeof(gmu) },
        [NativeA630WindowSmmu] = { smmu, sizeof(smmu) },
        [NativeA630WindowPdc] = { pdc, sizeof(pdc) },
        [NativeA630WindowPdcSequence] = { sequence, sizeof(sequence) }
    };
    struct NativeA630WindowView bad[NativeA630WindowCount];
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    uint32_t value = 0;
    uint64_t value64 = 0;

    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, views, &storage, &io) == 0);
    CHECK(io.cookie == &storage && io.read32 && io.read64 && io.write32 &&
        io.write64 && io.barrier);
    CHECK(NativeA630IoWrite32(&io, NativeA630WindowGmu, 0x10, 0xabcdef01u) == 0);
    CHECK(NativeA630IoRead32(&io, NativeA630WindowGmu, 0x10, &value) == 0);
    CHECK(value == 0xabcdef01u);
    CHECK(NativeA630IoWrite32(&io, NativeA630WindowGpucc, 0x100c, 0x80000001u) == 0);
    CHECK(NativeA630IoRead32(&io, NativeA630WindowGpucc, 0x100c, &value) == 0);
    CHECK(value == 0x80000001u);
    CHECK(NativeA630IoWrite32(&io, NativeA630WindowSmmu, sizeof(smmu) - 4,
        0x55aa55aau) == 0);
    CHECK(NativeA630IoRead32(&io, NativeA630WindowSmmu, sizeof(smmu) - 4,
        &value) == 0 && value == 0x55aa55aau);
    CHECK(NativeA630IoWrite64(&io, NativeA630WindowSmmu, 0x20,
        UINT64_C(0x123456789abcdef0)) == 0);
    CHECK(NativeA630IoRead64(&io, NativeA630WindowSmmu, 0x20,
        &value64) == 0 && value64 == UINT64_C(0x123456789abcdef0));
    CHECK(NativeA630IoRead32(&io, NativeA630WindowGmu, sizeof(gmu), &value) == 1);
    CHECK(NativeA630IoWrite32(&io, NativeA630WindowGmu, 2, 1) == 1);
    CHECK(NativeA630IoRead64(&io, NativeA630WindowGmu, 4, &value64) == 1);
    CHECK(NativeA630IoWrite64(&io, NativeA630WindowGmu, 6, 1) == 1);
    CHECK(NativeA630IoWrite32(&io,
        (enum NativeA630WindowKind)NativeA630WindowCount, 0, 1) == 1);
    CHECK(NativeA630IoRead32(&io, NativeA630WindowGmu, 0, NULL) == 1);
    CHECK(NativeA630IoRead32(NULL, NativeA630WindowGmu, 0, &value) == 1);
    CHECK(NativeA630IoWrite32(NULL, NativeA630WindowGmu, 0, 1) == 1);
    CHECK(NativeA630IoRead64(NULL, NativeA630WindowGmu, 0, &value64) == 1);
    CHECK(NativeA630IoWrite64(NULL, NativeA630WindowGmu, 0, 1) == 1);
    CHECK(NativeA630IoBarrier(&io) == 0);
    CHECK(NativeA630IoBarrier(NULL) == 1);

    for (size_t index = 0; index < NativeA630WindowCount; index++) {
        bad[index] = views[index];
    }
    bad[NativeA630WindowSmmu].base = smmu + 4;
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, bad, &storage, &io) == 0);
    CHECK(NativeA630IoRead64(&io, NativeA630WindowSmmu, 0x20, &value64) == 1);
    bad[NativeA630WindowSmmu] = views[NativeA630WindowSmmu];
    bad[NativeA630WindowGmu].base = NULL;
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, bad, &storage, &io) == 1);
    bad[NativeA630WindowGmu] = views[NativeA630WindowGmu];
    bad[NativeA630WindowGpu].bytes = 0;
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, bad, &storage, &io) == 1);
    bad[NativeA630WindowGpu] = views[NativeA630WindowGpu];
    bad[NativeA630WindowSmmu].bytes = 0x10001;
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, bad, &storage, &io) == 1);
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, views, NULL, &io) == 1);
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, views, &storage, NULL) == 1);

    puts("PASS: A630 seven-window MMIO bounds and routing checks");
    return 0;
}
