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
native_a630_lifecycle_boot_gmu(void *cookie)
{
    struct NativeA630Lifecycle *lifecycle = native_a630_lifecycle(cookie);

    return lifecycle == NULL || lifecycle->boot_gmu == NULL ?
        -1 : lifecycle->boot_gmu(lifecycle->boot_cookie);
}

static int
native_a630_lifecycle_program_smmu(void *cookie)
{
    struct NativeA630Lifecycle *lifecycle = native_a630_lifecycle(cookie);

    return lifecycle == NULL || lifecycle->program_smmu == NULL ?
        -1 : lifecycle->program_smmu(lifecycle->smmu_cookie);
}

static int
native_a630_lifecycle_quiesce(void *cookie)
{
    struct NativeA630Lifecycle *lifecycle = native_a630_lifecycle(cookie);

    return lifecycle == NULL || lifecycle->board == NULL ?
        -1 : (int)NativeA630BoardQuiesce(lifecycle->board);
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
        lifecycle->gmu == NULL || lifecycle->profile == NULL ||
        lifecycle->firmware == NULL || lifecycle->views == NULL ||
        lifecycle->wait_us == NULL || lifecycle->boot_gmu == NULL ||
        lifecycle->program_smmu == NULL) {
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
