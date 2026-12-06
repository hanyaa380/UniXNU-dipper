/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_HFI_H
#define NATIVE_A630_HFI_H

#include "NativeA630Io.h"
#include "NativeA630Profile.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NativeA630HfiSharedBytes = 0x4000u,
    NativeA630HfiQueueWords = 1024u,
    NativeA630HfiResponseWords = 16u,
    NativeA630HfiMaxGpuLevels = 16u,
    NativeA630HfiMaxGmuLevels = 4u,
    NativeA630HfiMaxCnocCommands = 6u,
    NativeA630HfiMaxDdrCommands = 8u,
    NativeA630HfiMaxBandwidthLevels = 16u,
    NativeA630HfiDefaultPollBudget = 5000u,
    NativeA630HfiDefaultPollMicroseconds = 100u
};

struct NativeA630HfiPerformanceLevel {
    uint32_t hz;
    uint32_t vote;
};

struct NativeA630HfiBandwidth {
    uint32_t level_count;
    uint32_t cnoc_count;
    uint32_t ddr_count;
    uint32_t cnoc_wait_mask;
    uint32_t ddr_wait_mask;
    uint32_t cnoc_addresses[NativeA630HfiMaxCnocCommands];
    uint32_t cnoc_data[2][NativeA630HfiMaxCnocCommands];
    uint32_t ddr_addresses[NativeA630HfiMaxDdrCommands];
    uint32_t ddr_data[NativeA630HfiMaxBandwidthLevels]
        [NativeA630HfiMaxDdrCommands];
};

/* sync() must make CPU writes visible to the GMU and make GMU writes visible
 * to the CPU. The extent itself must already be exclusive, coherent and pinned
 * by the board. It is the queue table prepared by NativeA630GmuBootStart(),
 * using legacy queue ids 0/4/5. */
struct NativeA630HfiMemoryOps {
    void *cookie;
    int (*sync)(void *cookie, const volatile void *base, size_t bytes);
};

struct NativeA630HfiConfig {
    const struct NativeA630Profile *profile;
    const struct NativeA630Io *io;
    volatile uint8_t *shared;
    size_t shared_bytes;
    struct NativeA630HfiMemoryOps memory;
    uint32_t debug_iova;
    uint32_t debug_bytes;
    uint32_t boot_state;
    const struct NativeA630HfiPerformanceLevel *gpu_levels;
    size_t gpu_count;
    const struct NativeA630HfiPerformanceLevel *gmu_levels;
    size_t gmu_count;
    const struct NativeA630HfiBandwidth *bandwidth;
    void *wait_cookie;
    int (*wait_us)(void *cookie, uint32_t microseconds);
    unsigned poll_budget;
};

enum NativeA630HfiStage {
    NativeA630HfiStageNone = 0,
    NativeA630HfiStageInit,
    NativeA630HfiStageVersion,
    NativeA630HfiStagePerformance,
    NativeA630HfiStageBandwidth,
    NativeA630HfiStageTest,
    NativeA630HfiStageComplete
};

struct NativeA630Hfi {
    const struct NativeA630Io *io;
    volatile uint8_t *shared;
    size_t shared_bytes;
    uint32_t hfi_iova;
    struct NativeA630HfiMemoryOps memory;
    void *wait_cookie;
    int (*wait_us)(void *cookie, uint32_t microseconds);
    unsigned poll_budget;
    uint32_t sequence;
    uint32_t pending_header;
    uint32_t version;
    uint32_t acknowledged_mask;
    uint32_t published_commands;
    uint32_t poll_reads;
    uint32_t skipped_messages;
    uint32_t last_wire_header;
    uint32_t last_firmware_error;
    enum NativeA630HfiStage stage;
    bool attempted;
    bool completed;
    bool poisoned;
};

enum NativeA630HfiResult {
    NativeA630HfiOk = 0,
    NativeA630HfiNull,
    NativeA630HfiProfile,
    NativeA630HfiConfig,
    NativeA630HfiState,
    NativeA630HfiQueue,
    NativeA630HfiNoSpace,
    NativeA630HfiCorrupt,
    NativeA630HfiNotify,
    NativeA630HfiWait,
    NativeA630HfiTimeout,
    NativeA630HfiFirmwareError,
    NativeA630HfiUnexpected,
    NativeA630HfiPoisoned
};

/* Runs the pinned Linux a6xx_hfi_start_v1 order for legacy A630 firmware:
 * INIT, FW_VERSION, PERF_TABLE v1, BW_TABLE and TEST. The GMU must already be
 * running with the HFI control channel ready. Every command requires its own
 * matching ACK. Any failure after the first publication poisons the session;
 * queues and resources remain retained for the caller's external GMU stop. */
enum NativeA630HfiResult NativeA630HfiStart(struct NativeA630Hfi *hfi,
    const struct NativeA630HfiConfig *config);

/* Lower-level transport operations for a completed initialization. These are
 * exposed for later runtime DCVS messages and use the same pending-command,
 * sequence, ACK and poisoning rules as Start(). */
enum NativeA630HfiResult NativeA630HfiExchange(struct NativeA630Hfi *hfi,
    uint32_t id, const uint32_t *payload, size_t payload_words,
    uint32_t *response, size_t response_capacity, size_t *response_words);

#ifdef __cplusplus
}
#endif

#endif
