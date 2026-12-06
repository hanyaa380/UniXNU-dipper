/* SPDX-License-Identifier: MIT */
#include "NativeA630Smmu.h"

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
    SmmuBytes = 0x10000,
    SmmuGr1 = 0x1000,
    SmmuContextBank = 2,
    SmmuContextOffset = 0x6000,
    SmmuRows = 4,
    TablePages = 32,
    TablePhysical = 0x60000000,
    MappingPhysical = 0x80000000,
    MappingIova = 0x10000000,
    FaultS2cr = 0x00020000u,
    SmrValid = 1u << 31
};

_Alignas(4096) static uint64_t table_storage[TablePages * 512];
_Alignas(4096) static uint8_t smmu_memory[SmmuBytes];
_Alignas(4) static uint8_t dummy_window[4];

struct Fixture {
    int acquire_fail;
    int publish_fail;
    int release_fail;
    size_t acquire_calls;
    size_t publish_calls;
    size_t release_calls;
    size_t barriers;
    size_t fail_write_offset;
    int fail_write_armed;
    int corrupt_smr;
};

static struct Fixture *active_fixture;

static const struct NativeA630WindowView window_views[NativeA630WindowCount] = {
    [NativeA630WindowGcc] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowGpu] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowGpucc] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowGmu] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowSmmu] = { smmu_memory, sizeof(smmu_memory) },
    [NativeA630WindowPdc] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowPdcSequence] = { dummy_window, sizeof(dummy_window) }
};

static uint32_t *
word(uint32_t offset)
{
    return (uint32_t *)(void *)(smmu_memory + offset);
}

static int
acquire(void *cookie, size_t minimum_pages,
    struct NativeA630SmmuTablePool *pool)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->acquire_calls++;
    if (fixture->acquire_fail || pool == NULL ||
        minimum_pages > TablePages) {
        return 1;
    }
    *pool = (struct NativeA630SmmuTablePool){
        .tables = table_storage,
        .physical = TablePhysical,
        .capacity_pages = TablePages
    };
    return 0;
}

static int
publish(void *cookie, const struct NativeA630SmmuTablePool *pool,
    size_t table_pages)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->publish_calls++;
    return fixture->publish_fail || pool == NULL ||
        pool->tables != table_storage || pool->physical != TablePhysical ||
        table_pages == 0 || table_pages > pool->capacity_pages;
}

static int
release(void *cookie, const struct NativeA630SmmuTablePool *pool)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->release_calls++;
    return fixture->release_fail || pool == NULL ||
        pool->tables != table_storage || pool->physical != TablePhysical;
}

static int
barrier(void *cookie)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->barriers++;
    return 0;
}

static int
write32(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint32_t value)
{
    struct Fixture *fixture = active_fixture;

    (void)cookie;
    if (window != NativeA630WindowSmmu) {
        return 1;
    }
    if (fixture->fail_write_armed && fixture->fail_write_offset == offset) {
        fixture->fail_write_armed = 0;
        return 1;
    }
    if (offset == SmmuContextOffset + 0x58 || offset == 0x48) {
        *word((uint32_t)offset) &= ~value;
        return 0;
    }
    *word((uint32_t)offset) = value;
    if (fixture->corrupt_smr &&
        offset == 0x800 + 4u * NativeA630GpuSmmuSlot) {
        fixture->corrupt_smr = 0;
        *word((uint32_t)offset) ^= 2u;
    }
    return 0;
}

static void
bind_fixture(struct NativeA630IoStorage *storage, struct NativeA630Io *io,
    struct Fixture *fixture)
{
    active_fixture = fixture;
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, window_views, storage,
        io) == 0);
    io->write32 = write32;
}

static void
reset_smmu(void)
{
    memset(smmu_memory, 0, sizeof(smmu_memory));
    memset(table_storage, 0, sizeof(table_storage));
    *word(0x20) = (1u << 30) | (1u << 27) | (4u << 9) | SmmuRows;
    *word(0x24) = 0x10000000u | SmmuRows;
    *word(0x28) = 0x1433u;
    *word(0x00) = 0x436u;
    *word(0x48) = 0;
    for (unsigned slot = 0; slot < SmmuRows; slot++) {
        *word(0x800 + 4u * slot) = 0;
        *word(0xc00 + 4u * slot) = FaultS2cr;
    }
    *word(SmmuGr1 + 4u * SmmuContextBank) = 0;
    *word(SmmuContextOffset) = 0;
}

static struct NativeA630SmmuConfig
config_for(struct Fixture *fixture, struct NativeA630Io *io,
    const ArmSmmu4KRange *range)
{
    return (struct NativeA630SmmuConfig){
        .profile = &NativeA630DefaultProfile,
        .memory = {
            .cookie = fixture,
            .acquire = acquire,
            .publish = publish,
            .release = release
        },
        .io = {
            .io = io,
            .barrier_cookie = fixture,
            .barrier = barrier
        },
        .ranges = range,
        .range_count = 1,
        .table_capacity_pages = TablePages,
        .asid = NativeA630GpuContextBank,
        .poll_budget = NativeA630SmmuDefaultPollBudget,
        .coherent_walk = 1
    };
}

static void
success_path(void)
{
    const ArmSmmu4KRange range = {
        .iova = MappingIova,
        .physical = MappingPhysical,
        .bytes = 4096,
        .permissions = ArmSmmu4KRead | ArmSmmu4KWrite,
        .writeback = 0,
        .shareability = 3
    };
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Smmu smmu = {};
    struct NativeA630SmmuConfig config;

    reset_smmu();
    bind_fixture(&storage, &io, &fixture);
    config = config_for(&fixture, &io, &range);
    CHECK(NativeA630SmmuPrepare(&smmu, &config) == NativeA630SmmuOk);
    CHECK(smmu.acquired && smmu.prepared && !smmu.tables_retained);
    CHECK(fixture.acquire_calls == 1 && fixture.publish_calls == 1 &&
        fixture.release_calls == 0);
    CHECK(smmu.table_result.root_physical == TablePhysical);
    CHECK(smmu.table_result.table_pages > 0 &&
        smmu.table_result.table_pages <= TablePages);

    {
        const enum NativeA630SmmuResult result =
            NativeA630SmmuProgramContext(&smmu);
        if (result != NativeA630SmmuOk) {
            fprintf(stderr, "program result=%d arm=%d phase=%u cb=%#llx\n",
                (int)result, (int)smmu.last_arm_status, smmu.program.phase,
                (unsigned long long)smmu.program.context_offset);
        }
        CHECK(result == NativeA630SmmuOk);
    }
    CHECK(smmu.attempted && smmu.programmed && smmu.tables_retained);
    CHECK(smmu.last_arm_status == ArmSmmu4KSuccess);
    CHECK((*word(SmmuContextOffset) & 1u) != 0);

    CHECK(NativeA630SmmuAttach(&smmu) == NativeA630SmmuOk);
    CHECK(smmu.attached && smmu.streams.attached && !smmu.poisoned);
    CHECK(*word(0x800 + 4u * NativeA630GpuSmmuSlot) ==
        (SmrValid | NativeA630DefaultProfile.gpu_stream));
    CHECK(*word(0xc00 + 4u * NativeA630GpuSmmuSlot) ==
        NativeA630GpuContextBank);
    CHECK(NativeA630SmmuObserve(&smmu) == NativeA630SmmuOk);
    CHECK(smmu.stream_result.streams_verified == 1);

    CHECK(NativeA630SmmuStop(&smmu) == NativeA630SmmuOk);
    CHECK(!smmu.attached && smmu.faulted && !smmu.programmed && smmu.disabled);
    CHECK(smmu.tables_retained && fixture.release_calls == 0);
    CHECK(*word(0x800 + 4u * NativeA630GpuSmmuSlot) ==
        (SmrValid | NativeA630DefaultProfile.gpu_stream));
    CHECK(*word(0xc00 + 4u * NativeA630GpuSmmuSlot) == FaultS2cr);
    CHECK(*word(SmmuContextOffset) == 0);
    CHECK(NativeA630SmmuReleaseUnused(&smmu) == NativeA630SmmuState);
}

static void
stream_fault_precondition(void)
{
    const ArmSmmu4KRange range = {
        MappingIova, MappingPhysical, 4096,
        ArmSmmu4KRead | ArmSmmu4KWrite, 0, 3
    };
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Smmu smmu = {};
    struct NativeA630SmmuConfig config;

    reset_smmu();
    *word(0xc00 + 4u * NativeA630GpuSmmuSlot) = NativeA630GpuContextBank;
    bind_fixture(&storage, &io, &fixture);
    config = config_for(&fixture, &io, &range);
    CHECK(NativeA630SmmuPrepare(&smmu, &config) == NativeA630SmmuOk);
    CHECK(NativeA630SmmuProgramContext(&smmu) == NativeA630SmmuStreams);
    CHECK(!smmu.programmed && !smmu.tables_retained && !smmu.poisoned);
    CHECK(fixture.release_calls == 1 && *word(SmmuContextOffset) == 0);
}

static void
program_failure_retains_tables(void)
{
    const ArmSmmu4KRange range = {
        MappingIova, MappingPhysical, 4096,
        ArmSmmu4KRead | ArmSmmu4KWrite, 0, 3
    };
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Smmu smmu = {};
    struct NativeA630SmmuConfig config;

    reset_smmu();
    bind_fixture(&storage, &io, &fixture);
    config = config_for(&fixture, &io, &range);
    CHECK(NativeA630SmmuPrepare(&smmu, &config) == NativeA630SmmuOk);
    fixture.fail_write_offset = SmmuContextOffset;
    fixture.fail_write_armed = 1;
    CHECK(NativeA630SmmuProgramContext(&smmu) ==
        NativeA630SmmuProgramError);
    CHECK(smmu.attempted && !smmu.programmed && smmu.tables_retained &&
        smmu.poisoned);
    CHECK(fixture.release_calls == 0 && *word(SmmuContextOffset) == 0);
    CHECK(NativeA630SmmuStop(&smmu) == NativeA630SmmuState);
}

static void
attach_failure_quarantines_routes(void)
{
    const ArmSmmu4KRange range = {
        MappingIova, MappingPhysical, 4096,
        ArmSmmu4KRead | ArmSmmu4KWrite, 0, 3
    };
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Smmu smmu = {};
    struct NativeA630SmmuConfig config;

    reset_smmu();
    bind_fixture(&storage, &io, &fixture);
    config = config_for(&fixture, &io, &range);
    CHECK(NativeA630SmmuPrepare(&smmu, &config) == NativeA630SmmuOk);
    CHECK(NativeA630SmmuProgramContext(&smmu) == NativeA630SmmuOk);
    fixture.corrupt_smr = 1;
    CHECK(NativeA630SmmuAttach(&smmu) == NativeA630SmmuAttachError);
    CHECK(!smmu.attached && smmu.poisoned && smmu.tables_retained);
    CHECK(smmu.streams.poisoned && fixture.release_calls == 0);
    CHECK(*word(0x800 + 4u * NativeA630GpuSmmuSlot) ==
        (SmrValid | NativeA630DefaultProfile.gpu_stream));
    CHECK(*word(0xc00 + 4u * NativeA630GpuSmmuSlot) == FaultS2cr);
}

static void
disable_failure_retains_context(void)
{
    const ArmSmmu4KRange range = {
        MappingIova, MappingPhysical, 4096,
        ArmSmmu4KRead | ArmSmmu4KWrite, 0, 3
    };
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Smmu smmu = {};
    struct NativeA630SmmuConfig config;

    reset_smmu();
    bind_fixture(&storage, &io, &fixture);
    config = config_for(&fixture, &io, &range);
    CHECK(NativeA630SmmuPrepare(&smmu, &config) == NativeA630SmmuOk);
    CHECK(NativeA630SmmuProgramContext(&smmu) == NativeA630SmmuOk);
    CHECK(NativeA630SmmuAttach(&smmu) == NativeA630SmmuOk);
    fixture.fail_write_offset = SmmuContextOffset;
    fixture.fail_write_armed = 1;
    CHECK(NativeA630SmmuStop(&smmu) == NativeA630SmmuDisableError);
    CHECK(smmu.faulted && smmu.programmed && !smmu.disabled && smmu.poisoned);
    CHECK(smmu.tables_retained && fixture.release_calls == 0);
    CHECK(*word(0xc00 + 4u * NativeA630GpuSmmuSlot) == FaultS2cr);
    CHECK((*word(SmmuContextOffset) & 1u) != 0);
}

static void
prepare_failures_release_only_before_mutation(void)
{
    const ArmSmmu4KRange range = {
        MappingIova, MappingPhysical, 4096,
        ArmSmmu4KRead | ArmSmmu4KWrite, 0, 3
    };
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Smmu smmu = {};
    struct NativeA630SmmuConfig config;

    reset_smmu();
    bind_fixture(&storage, &io, &fixture);
    config = config_for(&fixture, &io, &range);
    fixture.acquire_fail = 1;
    CHECK(NativeA630SmmuPrepare(&smmu, &config) == NativeA630SmmuMemory);
    CHECK(!smmu.acquired && fixture.acquire_calls == 1 &&
        fixture.release_calls == 0);

    memset(&fixture, 0, sizeof(fixture));
    memset(&smmu, 0, sizeof(smmu));
    config = config_for(&fixture, &io, &range);
    fixture.publish_fail = 1;
    CHECK(NativeA630SmmuPrepare(&smmu, &config) == NativeA630SmmuPublish);
    CHECK(!smmu.acquired && fixture.release_calls == 1);

    memset(&fixture, 0, sizeof(fixture));
    memset(&smmu, 0, sizeof(smmu));
    config = config_for(&fixture, &io, &range);
    fixture.publish_fail = 1;
    fixture.release_fail = 1;
    CHECK(NativeA630SmmuPrepare(&smmu, &config) == NativeA630SmmuRollback);
    CHECK(smmu.acquired && smmu.tables_retained && smmu.poisoned);

    memset(&fixture, 0, sizeof(fixture));
    memset(&smmu, 0, sizeof(smmu));
    config = config_for(&fixture, &io, &range);
    config.profile = NULL;
    CHECK(NativeA630SmmuPrepare(&smmu, &config) == NativeA630SmmuProfile);
    CHECK(NativeA630SmmuPrepare(NULL, &config) == NativeA630SmmuNull);
}

int
main(void)
{
    success_path();
    stream_fault_precondition();
    program_failure_retains_tables();
    attach_failure_quarantines_routes();
    disable_failure_retains_context();
    prepare_failures_release_only_before_mutation();
    puts("PASS: A630 GPU SMMU table build, exact stream attach and ordered teardown");
    return 0;
}
