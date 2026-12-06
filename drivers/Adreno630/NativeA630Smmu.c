/* SPDX-License-Identifier: MIT */
#include "NativeA630Smmu.h"

#include <stddef.h>

static int
native_a630_smmu_read32(void *cookie, size_t offset, uint32_t *value)
{
    struct NativeA630Smmu *smmu = (struct NativeA630Smmu *)cookie;

    return NativeA630IoRead32(smmu->io.io, NativeA630WindowSmmu, offset,
        value);
}

static int
native_a630_smmu_read64(void *cookie, size_t offset, uint64_t *value)
{
    struct NativeA630Smmu *smmu = (struct NativeA630Smmu *)cookie;

    return NativeA630IoRead64(smmu->io.io, NativeA630WindowSmmu, offset,
        value);
}

static int
native_a630_smmu_write32(void *cookie, size_t offset, uint32_t value)
{
    struct NativeA630Smmu *smmu = (struct NativeA630Smmu *)cookie;

    return NativeA630IoWrite32(smmu->io.io, NativeA630WindowSmmu, offset,
        value);
}

static int
native_a630_smmu_write64(void *cookie, size_t offset, uint64_t value)
{
    struct NativeA630Smmu *smmu = (struct NativeA630Smmu *)cookie;

    return NativeA630IoWrite64(smmu->io.io, NativeA630WindowSmmu, offset,
        value);
}

static int
native_a630_smmu_barrier(void *cookie)
{
    struct NativeA630Smmu *smmu = (struct NativeA630Smmu *)cookie;

    return smmu->io.barrier(smmu->io.barrier_cookie);
}

static enum NativeA630SmmuResult
native_a630_smmu_release_unused(struct NativeA630Smmu *smmu)
{
    if (smmu == NULL || !smmu->acquired) {
        return NativeA630SmmuState;
    }
    if (smmu->attempted || smmu->tables_retained) {
        return NativeA630SmmuState;
    }
    if (smmu->memory.release(smmu->memory.cookie, &smmu->pool) != 0) {
        smmu->tables_retained = true;
        smmu->poisoned = true;
        return NativeA630SmmuRollback;
    }
    smmu->pool = (struct NativeA630SmmuTablePool){};
    smmu->acquired = false;
    smmu->prepared = false;
    return NativeA630SmmuOk;
}

static enum NativeA630SmmuResult
native_a630_smmu_validate(const struct NativeA630SmmuConfig *config)
{
    size_t leaves = 0;

    if (config == NULL) {
        return NativeA630SmmuNull;
    }
    if (NativeA630ValidateProfile(config->profile) != NativeA630ProfileOk) {
        return NativeA630SmmuProfile;
    }
    if (config->memory.acquire == NULL || config->memory.publish == NULL ||
        config->memory.release == NULL || config->io.io == NULL ||
        config->io.io->read32 == NULL || config->io.io->read64 == NULL ||
        config->io.io->write32 == NULL || config->io.io->write64 == NULL ||
        config->io.barrier == NULL || config->ranges == NULL ||
        config->range_count == 0 || config->table_capacity_pages == 0 ||
        config->asid == 0 || config->asid > UINT16_MAX ||
        config->poll_budget == 0 || config->poll_budget > 1048576 ||
        config->coherent_walk > 1) {
        return NativeA630SmmuConfig;
    }
    for (size_t index = 0; index < config->range_count; index++) {
        size_t pages;

        if (config->ranges[index].bytes == 0 ||
            (config->ranges[index].bytes & 4095u) != 0) {
            return NativeA630SmmuConfig;
        }
        pages = config->ranges[index].bytes / 4096u;
        if (pages > SIZE_MAX - leaves) {
            return NativeA630SmmuConfig;
        }
        leaves += pages;
    }
    if (leaves == 0 || leaves > (SIZE_MAX - 1) / 3) {
        return NativeA630SmmuConfig;
    }
    return NativeA630SmmuOk;
}

enum NativeA630SmmuResult
NativeA630SmmuPrepare(struct NativeA630Smmu *smmu,
    const struct NativeA630SmmuConfig *config)
{
    enum NativeA630SmmuResult result;
    size_t leaf_budget = 0;
    ArmSmmu4KStatus status;

    if (smmu == NULL) {
        return NativeA630SmmuNull;
    }
    if (smmu->acquired || smmu->prepared || smmu->attempted) {
        return NativeA630SmmuState;
    }
    *smmu = (struct NativeA630Smmu){};
    result = native_a630_smmu_validate(config);
    if (result != NativeA630SmmuOk) {
        return result;
    }
    smmu->profile = config->profile;
    smmu->memory = config->memory;
    smmu->io = config->io;
    smmu->asid = config->asid;
    smmu->poll_budget = config->poll_budget;

    if (smmu->memory.acquire(smmu->memory.cookie,
        config->table_capacity_pages, &smmu->pool) != 0) {
        return NativeA630SmmuMemory;
    }
    smmu->acquired = true;
    if (smmu->pool.tables == NULL || (smmu->pool.physical & 4095u) != 0 ||
        ((uintptr_t)smmu->pool.tables & 7u) != 0 ||
        smmu->pool.capacity_pages < config->table_capacity_pages) {
        result = NativeA630SmmuMemory;
        goto release;
    }
    for (size_t index = 0; index < config->range_count; index++) {
        leaf_budget += config->ranges[index].bytes / 4096u;
    }

    smmu->region = (ArmSmmu4KConfig){
        .input_bits = NativeA630SmmuInputBits,
        .output_bits = NativeA630SmmuOutputBits,
        .table_physical = smmu->pool.physical,
        .leaf_budget = leaf_budget
    };
    status = ArmSmmu4KBuild(&smmu->region, config->ranges,
        config->range_count, smmu->pool.tables, smmu->pool.capacity_pages,
        &smmu->table_result);
    smmu->last_arm_status = status;
    if (status != ArmSmmu4KSuccess ||
        smmu->table_result.root_physical != smmu->pool.physical ||
        smmu->table_result.upper_region != 0 ||
        smmu->table_result.table_pages > smmu->pool.capacity_pages) {
        result = NativeA630SmmuBuild;
        goto release;
    }
    if (smmu->memory.publish(smmu->memory.cookie, &smmu->pool,
        smmu->table_result.table_pages) != 0) {
        result = NativeA630SmmuPublish;
        goto release;
    }

    smmu->context = (ArmSmmu4KContextConfig){
        .lower = &smmu->region,
        .upper = NULL,
        .lower_tables = &smmu->table_result,
        .upper_tables = NULL,
        .id0 = 0,
        .id2 = 0,
        .asid = smmu->asid,
        .coherent_walk = config->coherent_walk,
        .stall_on_fault = 0,
        .continue_after_fault = 1,
        .ttbr0_switched = 0
    };
    smmu->arm_io = (ArmSmmu4KIo){
        .cookie = smmu,
        .register_bytes = (size_t)smmu->profile->windows[NativeA630WindowSmmu].bytes,
        .read32 = native_a630_smmu_read32,
        .read64 = native_a630_smmu_read64,
        .write32 = native_a630_smmu_write32,
        .write64 = native_a630_smmu_write64,
        .barrier = native_a630_smmu_barrier
    };
    smmu->prepared = true;
    return NativeA630SmmuOk;

release:
    if (native_a630_smmu_release_unused(smmu) != NativeA630SmmuOk) {
        return NativeA630SmmuRollback;
    }
    return result;
}

enum NativeA630SmmuResult
NativeA630SmmuProgramContext(struct NativeA630Smmu *smmu)
{
    const ArmSmmu4KStream route = {
        .slot = NativeA630GpuSmmuSlot,
        .sid = (uint16_t)(smmu == NULL || smmu->profile == NULL ? 0 :
            smmu->profile->gpu_stream)
    };
    ArmSmmu4KStatus status;

    if (smmu == NULL) {
        return NativeA630SmmuNull;
    }
    if (!smmu->prepared || smmu->attempted || smmu->programmed ||
        smmu->poisoned) {
        return NativeA630SmmuState;
    }
    status = ArmSmmu4KCheckFaultedStreams(&smmu->arm_io, &route, 1,
        smmu->profile->gpu_context_bank, &smmu->stream_result);
    smmu->last_arm_status = status;
    if (status != ArmSmmu4KSuccess) {
        if (native_a630_smmu_release_unused(smmu) != NativeA630SmmuOk) {
            return NativeA630SmmuRollback;
        }
        return NativeA630SmmuStreams;
    }

    smmu->attempted = true;
    smmu->tables_retained = true;
    status = ArmSmmu4KProgramDisabledContext(&smmu->arm_io,
        smmu->profile->gpu_context_bank, &smmu->context, smmu->poll_budget,
        &smmu->program);
    smmu->last_arm_status = status;
    if (status != ArmSmmu4KSuccess) {
        smmu->poisoned = true;
        return NativeA630SmmuProgramError;
    }
    smmu->programmed = true;
    return NativeA630SmmuOk;
}

enum NativeA630SmmuResult
NativeA630SmmuAttach(struct NativeA630Smmu *smmu)
{
    const ArmSmmu4KStream route = {
        .slot = NativeA630GpuSmmuSlot,
        .sid = (uint16_t)(smmu == NULL || smmu->profile == NULL ? 0 :
            smmu->profile->gpu_stream)
    };
    ArmSmmu4KStatus status;

    if (smmu == NULL) {
        return NativeA630SmmuNull;
    }
    if (!smmu->prepared || !smmu->programmed || smmu->attached ||
        smmu->faulted || smmu->poisoned) {
        return NativeA630SmmuState;
    }
    status = ArmSmmu4KAttachStreams(&smmu->arm_io, &smmu->streams, &route, 1,
        smmu->profile->gpu_context_bank, &smmu->context,
        &smmu->stream_result);
    smmu->last_arm_status = status;
    if (status != ArmSmmu4KSuccess) {
        smmu->poisoned = true;
        return NativeA630SmmuAttachError;
    }
    smmu->attached = true;
    return NativeA630SmmuOk;
}

enum NativeA630SmmuResult
NativeA630SmmuObserve(struct NativeA630Smmu *smmu)
{
    ArmSmmu4KStatus status;

    if (smmu == NULL) {
        return NativeA630SmmuNull;
    }
    if (!smmu->attached || smmu->poisoned) {
        return NativeA630SmmuState;
    }
    status = ArmSmmu4KObserveOwnedStreams(&smmu->arm_io, &smmu->streams,
        &smmu->context, &smmu->stream_result);
    smmu->last_arm_status = status;
    return status == ArmSmmu4KSuccess ? NativeA630SmmuOk :
        NativeA630SmmuObserveError;
}

enum NativeA630SmmuResult
NativeA630SmmuFault(struct NativeA630Smmu *smmu)
{
    ArmSmmu4KStatus status;

    if (smmu == NULL) {
        return NativeA630SmmuNull;
    }
    if (!smmu->attached || smmu->poisoned) {
        return NativeA630SmmuState;
    }
    status = ArmSmmu4KFaultStreams(&smmu->arm_io, &smmu->streams,
        &smmu->stream_result);
    smmu->last_arm_status = status;
    if (status != ArmSmmu4KSuccess) {
        smmu->poisoned = true;
        return NativeA630SmmuFaultError;
    }
    smmu->attached = false;
    smmu->faulted = true;
    return NativeA630SmmuOk;
}

enum NativeA630SmmuResult
NativeA630SmmuDisable(struct NativeA630Smmu *smmu)
{
    ArmSmmu4KStatus status;

    if (smmu == NULL) {
        return NativeA630SmmuNull;
    }
    if (!smmu->programmed || smmu->attached || smmu->poisoned) {
        return NativeA630SmmuState;
    }
    status = ArmSmmu4KDisableOwnedContext(&smmu->arm_io,
        smmu->profile->gpu_context_bank, &smmu->context, smmu->poll_budget,
        &smmu->program);
    smmu->last_arm_status = status;
    if (status != ArmSmmu4KSuccess) {
        smmu->poisoned = true;
        return NativeA630SmmuDisableError;
    }
    smmu->programmed = false;
    smmu->disabled = true;
    return NativeA630SmmuOk;
}

enum NativeA630SmmuResult
NativeA630SmmuStop(struct NativeA630Smmu *smmu)
{
    enum NativeA630SmmuResult result;

    if (smmu == NULL) {
        return NativeA630SmmuNull;
    }
    if (smmu->attached) {
        result = NativeA630SmmuFault(smmu);
        if (result != NativeA630SmmuOk) {
            return result;
        }
    }
    if (smmu->programmed) {
        return NativeA630SmmuDisable(smmu);
    }
    if (smmu->prepared && !smmu->attempted) {
        return native_a630_smmu_release_unused(smmu);
    }
    return smmu->disabled ? NativeA630SmmuOk : NativeA630SmmuState;
}

enum NativeA630SmmuResult
NativeA630SmmuReleaseUnused(struct NativeA630Smmu *smmu)
{
    if (smmu == NULL) {
        return NativeA630SmmuNull;
    }
    return native_a630_smmu_release_unused(smmu);
}
