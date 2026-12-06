/* SPDX-License-Identifier: MIT */
#include "NativeA630Lifecycle.h"

#include <stddef.h>

static struct NativeA630Lifecycle *
native_a630_lifecycle(void *cookie)
{
    return (struct NativeA630Lifecycle *)cookie;
}

static int
native_a630_lifecycle_reserve(void *cookie)
{
    struct NativeA630Lifecycle *lifecycle = native_a630_lifecycle(cookie);

    return lifecycle == NULL || lifecycle->board == NULL ||
        lifecycle->profile == NULL || lifecycle->views == NULL ||
        lifecycle->wait_us == NULL ? -1 :
        (int)NativeA630BoardReserve(lifecycle->board, lifecycle->profile,
        lifecycle->views, lifecycle->wait_us, lifecycle->wait_cookie);
}

static int
native_a630_lifecycle_qualify_gmu(void *cookie)
{
    struct NativeA630Lifecycle *lifecycle = native_a630_lifecycle(cookie);

    if (lifecycle == NULL || lifecycle->gmu == NULL ||
        lifecycle->profile == NULL || lifecycle->firmware == NULL ||
        lifecycle->board == NULL) {
        return -1;
    }
    return (int)NativeA630GmuQualify(lifecycle->gmu, &lifecycle->board->io,
        lifecycle->profile, lifecycle->firmware->gmu,
        lifecycle->firmware->gmu_bytes);
}

static int
native_a630_lifecycle_hfi_sync(void *cookie, const volatile void *base,
    size_t bytes)
{
    struct NativeA630Lifecycle *lifecycle = native_a630_lifecycle(cookie);

    if (lifecycle == NULL || lifecycle->gmu_memory.flush == NULL) {
        return -1;
    }
    return lifecycle->gmu_memory.flush(lifecycle->gmu_memory.cookie, base,
        bytes);
}

static int
native_a630_lifecycle_boot_gmu(void *cookie)
{
    struct NativeA630Lifecycle *lifecycle = native_a630_lifecycle(cookie);
    struct NativeA630GmuBootConfig config;
    struct NativeA630GxRailConfig gx_config;
    struct NativeA630HfiConfig hfi_config;
    int status;

    if (lifecycle == NULL || lifecycle->gmu_boot == NULL ||
        lifecycle->firmware == NULL || lifecycle->gmu == NULL ||
        lifecycle->gx == NULL || lifecycle->board == NULL ||
        lifecycle->profile == NULL ||
        lifecycle->wait_us == NULL || lifecycle->hfi == NULL) {
        return NativeA630GmuBootNull;
    }
    config = (struct NativeA630GmuBootConfig){
        .profile = lifecycle->profile,
        .io = &lifecycle->board->io,
        .qualification = lifecycle->gmu,
        .firmware = lifecycle->firmware->gmu,
        .firmware_bytes = lifecycle->firmware->gmu_bytes,
        .memory = lifecycle->gmu_memory,
        .wait_cookie = lifecycle->wait_cookie,
        .wait_us = lifecycle->wait_us
    };
    status = (int)NativeA630GmuBootStart(lifecycle->gmu_boot, &config);
    if (status != 0) {
        return status;
    }
    gx_config = (struct NativeA630GxRailConfig){
        .profile = lifecycle->profile,
        .io = &lifecycle->board->io,
        .boot = lifecycle->gmu_boot,
        .wait_cookie = lifecycle->wait_cookie,
        .wait_us = lifecycle->wait_us,
        .poll_budget = NativeA630GxDefaultPollBudget
    };
    status = (int)NativeA630GxRailStart(lifecycle->gx, &gx_config);
    if (status != 0) {
        return status;
    }
    status = (int)NativeA630GmuBootStartHfi(lifecycle->gmu_boot);
    if (status != 0) {
        return status;
    }
    hfi_config = lifecycle->hfi_config;
    hfi_config.profile = lifecycle->profile;
    hfi_config.io = &lifecycle->board->io;
    hfi_config.shared = lifecycle->gmu_boot->memory.hfi;
    hfi_config.shared_bytes = lifecycle->gmu_boot->memory.hfi_bytes;
    hfi_config.memory = (struct NativeA630HfiMemoryOps){
        .cookie = lifecycle,
        .sync = native_a630_lifecycle_hfi_sync
    };
    hfi_config.wait_cookie = lifecycle->wait_cookie;
    hfi_config.wait_us = lifecycle->wait_us;
    if (hfi_config.poll_budget == 0u) {
        hfi_config.poll_budget = NativeA630HfiDefaultPollBudget;
    }
    return (int)NativeA630HfiStart(lifecycle->hfi, &hfi_config);
}

static int
native_a630_lifecycle_program_smmu(void *cookie)
{
    struct NativeA630Lifecycle *lifecycle = native_a630_lifecycle(cookie);
    enum NativeA630SmmuResult result;

    if (lifecycle == NULL || lifecycle->smmu == NULL ||
        lifecycle->smmu_config == NULL) {
        return NativeA630SmmuNull;
    }
    result = NativeA630SmmuPrepare(lifecycle->smmu,
        lifecycle->smmu_config);
    if (result != NativeA630SmmuOk) {
        return (int)result;
    }
    result = NativeA630SmmuProgramContext(lifecycle->smmu);
    if (result != NativeA630SmmuOk) {
        return (int)result;
    }
    result = NativeA630SmmuAttach(lifecycle->smmu);
    if (result != NativeA630SmmuOk) {
        return (int)result;
    }
    return (int)NativeA630SmmuObserve(lifecycle->smmu);
}

static int
native_a630_lifecycle_quiesce(void *cookie)
{
    struct NativeA630Lifecycle *lifecycle = native_a630_lifecycle(cookie);
    int status;

    if (lifecycle == NULL || lifecycle->board == NULL ||
        lifecycle->gmu_boot == NULL || lifecycle->gx == NULL ||
        lifecycle->smmu == NULL) {
        return -1;
    }
    if (lifecycle->smmu->attempted) {
        status = (int)NativeA630SmmuStop(lifecycle->smmu);
        if (status != 0) {
            return status;
        }
    }
    if (lifecycle->gx->active) {
        status = (int)NativeA630GxRailStop(lifecycle->gx);
        if (status != 0) {
            return status;
        }
    }
    if (lifecycle->gmu_boot->running) {
        status = (int)NativeA630GmuBootStop(lifecycle->gmu_boot);
        if (status != 0) {
            return status;
        }
    } else if (lifecycle->gmu_boot->memory_prepared) {
        return NativeA630GmuBootState;
    }
    return (int)NativeA630BoardQuiesce(lifecycle->board);
}

int
NativeA630LifecycleBoardOps(struct NativeA630Lifecycle *lifecycle,
    struct NativeA630BoardOps *ops)
{
    if (ops == NULL) {
        return -1;
    }
    *ops = (struct NativeA630BoardOps){};
    if (lifecycle == NULL || lifecycle->board == NULL ||
        lifecycle->gmu == NULL || lifecycle->gmu_boot == NULL ||
        lifecycle->gx == NULL || lifecycle->hfi == NULL ||
        lifecycle->smmu == NULL ||
        lifecycle->smmu_config == NULL ||
        lifecycle->profile == NULL || lifecycle->firmware == NULL ||
        lifecycle->views == NULL || lifecycle->wait_us == NULL ||
        lifecycle->gmu_memory.prepare == NULL ||
        lifecycle->gmu_memory.flush == NULL ||
        lifecycle->gmu_memory.release == NULL ||
        lifecycle->smmu_config->profile != lifecycle->profile ||
        (lifecycle->hfi_config.profile != NULL &&
        lifecycle->hfi_config.profile != lifecycle->profile)) {
        return -1;
    }
    ops->cookie = lifecycle;
    ops->reserve = native_a630_lifecycle_reserve;
    ops->qualify_gmu = native_a630_lifecycle_qualify_gmu;
    ops->boot_gmu = native_a630_lifecycle_boot_gmu;
    ops->program_smmu = native_a630_lifecycle_program_smmu;
    ops->quiesce = native_a630_lifecycle_quiesce;
    return 0;
}
