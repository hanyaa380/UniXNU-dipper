/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_SMMU_H
#define NATIVE_A630_SMMU_H

#include "NativeA630Io.h"
#include "NativeA630Profile.h"
#include "ArmSmmu4KStreams.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Board-owned contiguous table storage. The pool must remain mapped, owned and
 * immutable after programming is attempted until the SMMU is independently
 * reset and every translation in flight has drained. */
struct NativeA630SmmuTablePool {
    uint64_t *tables;
    uint64_t physical;
    size_t capacity_pages;
};

/* Allocation and visible-memory publication are platform responsibilities.
 * publish() must clean or otherwise make the written descriptors visible to
 * the SMMU according to the board's real coherency, then order publication.
 * release() is legal only before the first SMMU context write. */
struct NativeA630SmmuMemoryOps {
    void *cookie;
    int (*acquire)(void *cookie, size_t minimum_pages,
        struct NativeA630SmmuTablePool *pool);
    int (*publish)(void *cookie, const struct NativeA630SmmuTablePool *pool,
        size_t table_pages);
    int (*release)(void *cookie, const struct NativeA630SmmuTablePool *pool);
};

/* The 32/64-bit accesses address only the already-owned SMMU window. barrier
 * must order real MMIO and table publication; the ordinary NativeA630Io CPU
 * fence is not a substitute for the board's device barrier. */
struct NativeA630SmmuIo {
    const struct NativeA630Io *io;
    void *barrier_cookie;
    int (*barrier)(void *cookie);
};

struct NativeA630SmmuConfig {
    const struct NativeA630Profile *profile;
    struct NativeA630SmmuMemoryOps memory;
    struct NativeA630SmmuIo io;
    const ArmSmmu4KRange *ranges;
    size_t range_count;
    size_t table_capacity_pages;
    unsigned asid;
    unsigned poll_budget;
    unsigned coherent_walk;
};

/* The adapter owns no allocator, clock, power, interrupt or global SMMU setup.
 * It composes the shared ArmSmmu4K primitives in this order: prepare inactive
 * native4K tables, prove the exact stream slots are faulting, program the
 * disabled bank, attach the exact GPU SID, observe it, then fault and disable
 * it on teardown. Table ownership is retained after the first bank write. */
struct NativeA630Smmu {
    const struct NativeA630Profile *profile;
    struct NativeA630SmmuMemoryOps memory;
    struct NativeA630SmmuIo io;
    struct NativeA630SmmuTablePool pool;
    ArmSmmu4KConfig region;
    ArmSmmu4KResult table_result;
    ArmSmmu4KContextConfig context;
    ArmSmmu4KProgramResult program;
    ArmSmmu4KStreamState streams;
    ArmSmmu4KStreamResult stream_result;
    ArmSmmu4KIo arm_io;
    ArmSmmu4KStatus last_arm_status;
    unsigned asid;
    unsigned poll_budget;
    bool acquired;
    bool prepared;
    bool attempted;
    bool programmed;
    bool attached;
    bool faulted;
    bool disabled;
    bool tables_retained;
    bool poisoned;
};

enum NativeA630SmmuResult {
    NativeA630SmmuOk = 0,
    NativeA630SmmuNull,
    NativeA630SmmuProfile,
    NativeA630SmmuConfig,
    NativeA630SmmuMemory,
    NativeA630SmmuBuild,
    NativeA630SmmuPublish,
    NativeA630SmmuStreams,
    NativeA630SmmuProgramError,
    NativeA630SmmuAttachError,
    NativeA630SmmuObserveError,
    NativeA630SmmuFaultError,
    NativeA630SmmuDisableError,
    NativeA630SmmuState,
    NativeA630SmmuRollback
};

enum NativeA630SmmuResult NativeA630SmmuPrepare(
    struct NativeA630Smmu *smmu, const struct NativeA630SmmuConfig *config);
enum NativeA630SmmuResult NativeA630SmmuProgramContext(
    struct NativeA630Smmu *smmu);
enum NativeA630SmmuResult NativeA630SmmuAttach(struct NativeA630Smmu *smmu);
enum NativeA630SmmuResult NativeA630SmmuObserve(struct NativeA630Smmu *smmu);
enum NativeA630SmmuResult NativeA630SmmuFault(struct NativeA630Smmu *smmu);
enum NativeA630SmmuResult NativeA630SmmuDisable(struct NativeA630Smmu *smmu);
enum NativeA630SmmuResult NativeA630SmmuStop(struct NativeA630Smmu *smmu);
/* Releases only a prepared pool that has never been programmed. */
enum NativeA630SmmuResult NativeA630SmmuReleaseUnused(
    struct NativeA630Smmu *smmu);

#ifdef __cplusplus
}
#endif

#endif
