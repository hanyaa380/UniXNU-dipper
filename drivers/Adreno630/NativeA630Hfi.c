/* SPDX-License-Identifier: MIT */
#include "NativeA630Hfi.h"

#include <string.h>

enum {
    HfiTableVersionOffset = 0u,
    HfiTableSizeOffset = 4u,
    HfiTableHeadOffset = 8u,
    HfiTableHeadSizeOffset = 12u,
    HfiTableCountOffset = 16u,
    HfiTableActiveOffset = 20u,
    HfiQueueStatusOffset = 0u,
    HfiQueueIovaOffset = 4u,
    HfiQueueTypeOffset = 8u,
    HfiQueueSizeOffset = 12u,
    HfiQueueDroppedOffset = 20u,
    HfiQueueReadIndexOffset = 40u,
    HfiQueueWriteIndexOffset = 44u,
    HfiTableBytes = 24u,
    HfiQueueHeaderBytes = 48u,
    HfiQueueCount = 3u,
    HfiCommandQueue = 0u,
    HfiResponseQueue = 1u,
    HfiDebugQueue = 2u,
    HfiQueueDataBytes = 0x1000u,
    HfiCommandId = 0u,
    HfiResponseId = 4u,
    HfiDebugId = 5u,
    HfiAckId = 126u,
    HfiFirmwareErrorId = 100u,
    HfiCommandType = 10u << 8,
    HfiMessageIdMask = 0xffu,
    HfiMessageWordsMask = 0xffu,
    HfiMessageSequenceMask = 0xfffu,
    HfiMessageSequenceShift = 20u,
    HfiMessageWordsShift = 8u,
    HfiMaxWireWords = 160u,
    HfiMaxResponseWireWords = 3u + NativeA630HfiResponseWords,
    HfiMaxHeaderWords = 255u,
    HfiInterruptMessageQueue = 1u << 0,
    G2hInterruptClrByteOffset = 0x5191u * 4u,
    G2hInterruptInfoByteOffset = 0x5192u * 4u,
    H2gInterruptSetByteOffset = 0x5194u * 4u
};

static uint32_t
native_a630_hfi_load(volatile uint8_t *base, uint32_t offset)
{
    return *(volatile uint32_t *)(void *)(base + offset);
}

static void
native_a630_hfi_store(volatile uint8_t *base, uint32_t offset, uint32_t value)
{
    *(volatile uint32_t *)(void *)(base + offset) = value;
}

static uint32_t
native_a630_hfi_queue_header(uint32_t queue)
{
    return HfiTableBytes + queue * HfiQueueHeaderBytes;
}

static uint32_t
native_a630_hfi_queue_data(uint32_t queue)
{
    return HfiQueueDataBytes * (queue + 1u);
}

static enum NativeA630HfiResult
native_a630_hfi_sync(const struct NativeA630Hfi *hfi)
{
    return hfi->memory.sync(hfi->memory.cookie, hfi->shared,
        hfi->shared_bytes) == 0 ? NativeA630HfiOk : NativeA630HfiCorrupt;
}

static enum NativeA630HfiResult
native_a630_hfi_validate_queues(const struct NativeA630Hfi *hfi)
{
    static const uint32_t ids[HfiQueueCount] = {
        HfiCommandId, HfiResponseId, HfiDebugId
    };
    uint32_t table_bytes = HfiTableBytes + HfiQueueCount * HfiQueueHeaderBytes;

    if (hfi->shared == NULL || hfi->shared_bytes < NativeA630HfiSharedBytes ||
        hfi->shared_bytes < table_bytes) {
        return NativeA630HfiConfig;
    }
    if (native_a630_hfi_load(hfi->shared, HfiTableVersionOffset) != 0u ||
        native_a630_hfi_load(hfi->shared, HfiTableSizeOffset) != table_bytes ||
        native_a630_hfi_load(hfi->shared, HfiTableHeadOffset) != 6u ||
        native_a630_hfi_load(hfi->shared, HfiTableHeadSizeOffset) != 12u ||
        native_a630_hfi_load(hfi->shared, HfiTableCountOffset) !=
            HfiQueueCount ||
        native_a630_hfi_load(hfi->shared, HfiTableActiveOffset) !=
            HfiQueueCount) {
        return NativeA630HfiQueue;
    }
    for (uint32_t queue = 0; queue < HfiQueueCount; queue++) {
        uint32_t header = native_a630_hfi_queue_header(queue);
        uint32_t read = native_a630_hfi_load(hfi->shared,
            header + HfiQueueReadIndexOffset);
        uint32_t write = native_a630_hfi_load(hfi->shared,
            header + HfiQueueWriteIndexOffset);

        if (native_a630_hfi_load(hfi->shared, header + HfiQueueStatusOffset) !=
                1u ||
            native_a630_hfi_load(hfi->shared, header + HfiQueueIovaOffset) !=
                hfi->hfi_iova + HfiQueueDataBytes * (queue + 1u) ||
            native_a630_hfi_load(hfi->shared, header + HfiQueueTypeOffset) !=
                (HfiCommandType | ids[queue]) ||
            native_a630_hfi_load(hfi->shared, header + HfiQueueSizeOffset) !=
                NativeA630HfiQueueWords ||
            read >= NativeA630HfiQueueWords || write >= NativeA630HfiQueueWords) {
            return NativeA630HfiQueue;
        }
    }
    return NativeA630HfiOk;
}

static enum NativeA630HfiResult
native_a630_hfi_notify(struct NativeA630Hfi *hfi)
{
    if (NativeA630IoWrite32(hfi->io, NativeA630WindowGmu,
        H2gInterruptSetByteOffset, HfiInterruptMessageQueue) != 0 ||
        NativeA630IoBarrier(hfi->io) != 0) {
        return NativeA630HfiNotify;
    }
    return NativeA630HfiOk;
}

static enum NativeA630HfiResult
native_a630_hfi_wait(struct NativeA630Hfi *hfi, unsigned *budget)
{
    while (*budget > 0u) {
        uint32_t value;

        (*budget)--;
        hfi->poll_reads++;
        if (NativeA630IoRead32(hfi->io, NativeA630WindowGmu,
            G2hInterruptInfoByteOffset, &value) != 0) {
            return NativeA630HfiCorrupt;
        }
        if ((value & HfiInterruptMessageQueue) != 0u) {
            if (NativeA630IoWrite32(hfi->io, NativeA630WindowGmu,
                G2hInterruptClrByteOffset, HfiInterruptMessageQueue) != 0 ||
                NativeA630IoBarrier(hfi->io) != 0) {
                return NativeA630HfiCorrupt;
            }
            return NativeA630HfiOk;
        }
        if (hfi->wait_us(hfi->wait_cookie,
            NativeA630HfiDefaultPollMicroseconds) != 0) {
            return NativeA630HfiWait;
        }
    }
    return NativeA630HfiTimeout;
}

static enum NativeA630HfiResult
native_a630_hfi_queue_read(struct NativeA630Hfi *hfi, uint32_t queue,
    uint32_t *packet, size_t capacity, size_t *packet_words)
{
    uint32_t header = native_a630_hfi_queue_header(queue);
    uint32_t data = native_a630_hfi_queue_data(queue);
    uint32_t read;
    uint32_t write;
    uint32_t size;
    uint32_t wire;
    uint32_t words;
    uint32_t index;
    enum NativeA630HfiResult result;

    *packet_words = 0;
    if ((result = native_a630_hfi_sync(hfi)) != NativeA630HfiOk) {
        return result;
    }
    size = native_a630_hfi_load(hfi->shared,
        header + HfiQueueSizeOffset);
    read = native_a630_hfi_load(hfi->shared,
        header + HfiQueueReadIndexOffset);
    write = native_a630_hfi_load(hfi->shared,
        header + HfiQueueWriteIndexOffset);
    if (size != NativeA630HfiQueueWords || read >= size || write >= size) {
        return NativeA630HfiQueue;
    }
    if (read == write) {
        return NativeA630HfiOk;
    }
    wire = native_a630_hfi_load(hfi->shared,
        data + read * sizeof(uint32_t));
    words = (wire >> HfiMessageWordsShift) & HfiMessageWordsMask;
    if (words == 0u || words > HfiMaxHeaderWords || words > capacity ||
        words > size) {
        return NativeA630HfiCorrupt;
    }
    index = read;
    for (uint32_t at = 0; at < words; at++) {
        packet[at] = native_a630_hfi_load(hfi->shared,
            data + index * sizeof(uint32_t));
        index = (index + 1u) % size;
    }
    if ((result = native_a630_hfi_sync(hfi)) != NativeA630HfiOk) {
        return result;
    }
    native_a630_hfi_store(hfi->shared,
        header + HfiQueueReadIndexOffset, index);
    *packet_words = words;
    return native_a630_hfi_sync(hfi);
}

static enum NativeA630HfiResult
native_a630_hfi_queue_write(struct NativeA630Hfi *hfi, uint32_t queue,
    const uint32_t *packet, uint32_t words)
{
    uint32_t header = native_a630_hfi_queue_header(queue);
    uint32_t data = native_a630_hfi_queue_data(queue);
    uint32_t read;
    uint32_t write;
    uint32_t size;
    uint32_t used;
    uint32_t free_words;
    uint32_t index;
    enum NativeA630HfiResult result;

    if ((result = native_a630_hfi_sync(hfi)) != NativeA630HfiOk) {
        return result;
    }
    size = native_a630_hfi_load(hfi->shared,
        header + HfiQueueSizeOffset);
    read = native_a630_hfi_load(hfi->shared,
        header + HfiQueueReadIndexOffset);
    write = native_a630_hfi_load(hfi->shared,
        header + HfiQueueWriteIndexOffset);
    if (size != NativeA630HfiQueueWords || read >= size || write >= size ||
        words == 0u || words > HfiMaxHeaderWords) {
        return NativeA630HfiQueue;
    }
    used = write >= read ? write - read : size - read + write;
    free_words = size - 1u - used;
    if (words > free_words) {
        native_a630_hfi_store(hfi->shared, header + HfiQueueDroppedOffset,
            native_a630_hfi_load(hfi->shared,
            header + HfiQueueDroppedOffset) + 1u);
        return NativeA630HfiNoSpace;
    }
    index = write;
    for (uint32_t at = 0; at < words; at++) {
        native_a630_hfi_store(hfi->shared,
            data + index * sizeof(uint32_t), packet[at]);
        index = (index + 1u) % size;
    }
    if ((result = native_a630_hfi_sync(hfi)) != NativeA630HfiOk) {
        return result;
    }
    native_a630_hfi_store(hfi->shared,
        header + HfiQueueWriteIndexOffset, index);
    return native_a630_hfi_sync(hfi);
}

static enum NativeA630HfiResult
native_a630_hfi_fail(struct NativeA630Hfi *hfi,
    enum NativeA630HfiResult result, bool poison)
{
    if (poison) {
        hfi->poisoned = true;
    }
    return result;
}

static enum NativeA630HfiResult
native_a630_hfi_exchange(struct NativeA630Hfi *hfi, uint32_t id,
    const uint32_t *payload, size_t payload_words, uint32_t *response,
    size_t response_capacity, size_t *response_words)
{
    uint32_t packet[HfiMaxWireWords];
    uint32_t sequence = (hfi->sequence + 1u) % HfiMessageSequenceMask;
    uint32_t command_words;
    unsigned budget = hfi->poll_budget;
    enum NativeA630HfiResult result;

    if (response_words != NULL) {
        *response_words = 0;
    }
    if (payload_words > 0u && payload == NULL) {
        return NativeA630HfiNull;
    }
    if (response_capacity > 0u && response_words == NULL) {
        return NativeA630HfiNull;
    }
    if (id > HfiMessageIdMask || payload_words > HfiMaxWireWords - 1u) {
        return NativeA630HfiConfig;
    }
    command_words = (uint32_t)payload_words + 1u;
    if (command_words > HfiMaxWireWords ||
        command_words > HfiMaxHeaderWords ||
        command_words > NativeA630HfiQueueWords - 1u) {
        return NativeA630HfiConfig;
    }
    hfi->sequence = sequence;
    hfi->pending_header = (sequence << HfiMessageSequenceShift) |
        (command_words << HfiMessageWordsShift) | (id & HfiMessageIdMask);
    packet[0] = hfi->pending_header;
    if (payload_words != 0u) {
        memcpy(&packet[1], payload, payload_words * sizeof(uint32_t));
    }
    result = native_a630_hfi_queue_write(hfi, HfiCommandQueue, packet,
        command_words);
    if (result != NativeA630HfiOk) {
        return result == NativeA630HfiNoSpace ? result :
            native_a630_hfi_fail(hfi, result, true);
    }
    hfi->published_commands++;
    if ((result = native_a630_hfi_notify(hfi)) != NativeA630HfiOk) {
        return native_a630_hfi_fail(hfi, result, true);
    }

    for (;;) {
        result = native_a630_hfi_wait(hfi, &budget);
        if (result != NativeA630HfiOk) {
            return native_a630_hfi_fail(hfi, result, true);
        }
        for (;;) {
            uint32_t reply[HfiMaxResponseWireWords];
            size_t words;
            uint32_t reply_id;

            result = native_a630_hfi_queue_read(hfi, HfiResponseQueue, reply,
                HfiMaxResponseWireWords, &words);
            if (result != NativeA630HfiOk) {
                return native_a630_hfi_fail(hfi, result, true);
            }
            if (words == 0u) {
                break;
            }
            hfi->last_wire_header = reply[0];
            reply_id = reply[0] & HfiMessageIdMask;
            if (reply_id == HfiFirmwareErrorId) {
                if (words < 2u) {
                    return native_a630_hfi_fail(hfi, NativeA630HfiCorrupt,
                        true);
                }
                hfi->last_firmware_error = reply[1];
                hfi->skipped_messages++;
                continue;
            }
            if (reply_id != HfiAckId || words < 3u) {
                return native_a630_hfi_fail(hfi,
                    reply_id == HfiAckId ? NativeA630HfiCorrupt :
                    NativeA630HfiUnexpected, true);
            }
            if (((reply[1] >> HfiMessageSequenceShift) &
                HfiMessageSequenceMask) != sequence) {
                hfi->skipped_messages++;
                continue;
            }
            if (reply[2] != 0u) {
                hfi->last_firmware_error = reply[2];
                return native_a630_hfi_fail(hfi, NativeA630HfiFirmwareError,
                    true);
            }
            if (response != NULL && response_capacity > 0u) {
                size_t available = words - 3u;
                size_t copied = available < response_capacity ? available :
                    response_capacity;

                if (copied != 0u) {
                    memcpy(response, &reply[3],
                        copied * sizeof(uint32_t));
                }
                *response_words = copied;
            }
            return NativeA630HfiOk;
        }
    }
}

static bool
native_a630_hfi_valid_config(const struct NativeA630HfiConfig *config)
{
    return config != NULL && config->profile != NULL && config->io != NULL &&
        config->shared != NULL &&
        ((uintptr_t)config->shared & 3u) == 0u &&
        config->shared_bytes >= NativeA630HfiSharedBytes &&
        config->shared_bytes >= config->profile->gmu_hfi_bytes &&
        config->memory.sync != NULL && config->wait_us != NULL &&
        config->poll_budget != 0u && config->debug_bytes != 0u &&
        config->bandwidth != NULL && config->bandwidth->level_count != 0u &&
        config->bandwidth->level_count <= NativeA630HfiMaxBandwidthLevels &&
        config->bandwidth->cnoc_count <= NativeA630HfiMaxCnocCommands &&
        config->bandwidth->ddr_count <= NativeA630HfiMaxDdrCommands &&
        config->gpu_count != 0u &&
        config->gpu_count <= NativeA630HfiMaxGpuLevels &&
        config->gpu_levels != NULL && config->gmu_count != 0u &&
        config->gmu_count <= NativeA630HfiMaxGmuLevels &&
        config->gmu_levels != NULL;
}

static enum NativeA630HfiResult
native_a630_hfi_send(struct NativeA630Hfi *hfi, enum NativeA630HfiStage stage,
    uint32_t id, const uint32_t *payload, size_t payload_words,
    uint32_t *response, size_t response_capacity, size_t *response_words)
{
    enum NativeA630HfiResult result;

    hfi->stage = stage;
    result = native_a630_hfi_exchange(hfi, id, payload, payload_words,
        response, response_capacity, response_words);
    if (result == NativeA630HfiOk) {
        hfi->acknowledged_mask |= 1u << (uint32_t)stage;
    }
    return result;
}

enum NativeA630HfiResult
NativeA630HfiStart(struct NativeA630Hfi *hfi,
    const struct NativeA630HfiConfig *config)
{
    uint32_t init_payload[4];
    uint32_t version_payload[1] = { 0x100a0000u };
    uint32_t perf_payload[2u + 2u * NativeA630HfiMaxGpuLevels +
        2u * NativeA630HfiMaxGmuLevels];
    uint32_t bw_payload[5u + NativeA630HfiMaxCnocCommands +
        2u * NativeA630HfiMaxCnocCommands + NativeA630HfiMaxDdrCommands +
        NativeA630HfiMaxBandwidthLevels * NativeA630HfiMaxDdrCommands];
    uint32_t version_response[1] = {};
    size_t perf_words;
    size_t bw_words;
    size_t payload_at;
    size_t response_words;
    enum NativeA630HfiResult result;

    if (hfi == NULL || config == NULL) {
        return NativeA630HfiNull;
    }
    if (hfi->attempted) {
        return hfi->poisoned ? NativeA630HfiPoisoned : NativeA630HfiState;
    }
    memset(hfi, 0, sizeof(*hfi));
    if (!native_a630_hfi_valid_config(config)) {
        return NativeA630HfiConfig;
    }
    if (NativeA630ValidateProfile(config->profile) != NativeA630ProfileOk) {
        return NativeA630HfiProfile;
    }
    hfi->io = config->io;
    hfi->shared = config->shared;
    hfi->shared_bytes = config->shared_bytes;
    hfi->hfi_iova = (uint32_t)config->profile->gmu_hfi_iova;
    hfi->memory = config->memory;
    hfi->wait_cookie = config->wait_cookie;
    hfi->wait_us = config->wait_us;
    hfi->poll_budget = config->poll_budget;
    if ((result = native_a630_hfi_validate_queues(hfi)) != NativeA630HfiOk) {
        return result;
    }
    hfi->attempted = true;

    init_payload[0] = 0u;
    init_payload[1] = config->debug_iova;
    init_payload[2] = config->debug_bytes;
    init_payload[3] = config->boot_state;
    result = native_a630_hfi_send(hfi, NativeA630HfiStageInit, 0u,
        init_payload, 4u, NULL, 0u, NULL);
    if (result != NativeA630HfiOk) {
        return result;
    }

    result = native_a630_hfi_send(hfi, NativeA630HfiStageVersion, 1u,
        version_payload, 1u, version_response, 1u, &response_words);
    if (result != NativeA630HfiOk) {
        return result;
    }
    if (response_words != 0u) {
        hfi->version = version_response[0];
    }

    memset(perf_payload, 0, sizeof(perf_payload));
    perf_payload[0] = (uint32_t)config->gpu_count;
    perf_payload[1] = (uint32_t)config->gmu_count;
    payload_at = 2u;
    for (size_t at = 0; at < config->gpu_count; at++) {
        perf_payload[payload_at++] = config->gpu_levels[at].vote;
        perf_payload[payload_at++] = config->gpu_levels[at].hz / 1000u;
    }
    for (size_t at = 0; at < config->gmu_count; at++) {
        size_t gmu_at = 2u +
            2u * NativeA630HfiMaxGpuLevels + 2u * at;

        perf_payload[gmu_at] = config->gmu_levels[at].vote;
        perf_payload[gmu_at + 1u] = config->gmu_levels[at].hz / 1000u;
    }
    perf_words = sizeof(perf_payload) / sizeof(perf_payload[0]);
    result = native_a630_hfi_send(hfi, NativeA630HfiStagePerformance, 4u,
        perf_payload, perf_words, NULL, 0u, NULL);
    if (result != NativeA630HfiOk) {
        return result;
    }

    payload_at = 0u;
    bw_payload[payload_at++] = config->bandwidth->level_count;
    bw_payload[payload_at++] = config->bandwidth->cnoc_count;
    bw_payload[payload_at++] = config->bandwidth->ddr_count;
    bw_payload[payload_at++] = config->bandwidth->cnoc_wait_mask;
    bw_payload[payload_at++] = config->bandwidth->ddr_wait_mask;
    for (size_t at = 0; at < NativeA630HfiMaxCnocCommands; at++) {
        bw_payload[payload_at++] = config->bandwidth->cnoc_addresses[at];
    }
    for (size_t command = 0; command < 2u; command++) {
        for (size_t at = 0; at < NativeA630HfiMaxCnocCommands; at++) {
            bw_payload[payload_at++] =
                config->bandwidth->cnoc_data[command][at];
        }
    }
    for (size_t at = 0; at < NativeA630HfiMaxDdrCommands; at++) {
        bw_payload[payload_at++] = config->bandwidth->ddr_addresses[at];
    }
    for (size_t level = 0; level < NativeA630HfiMaxBandwidthLevels; level++) {
        for (size_t at = 0; at < NativeA630HfiMaxDdrCommands; at++) {
            bw_payload[payload_at++] =
                config->bandwidth->ddr_data[level][at];
        }
    }
    bw_words = payload_at;
    result = native_a630_hfi_send(hfi, NativeA630HfiStageBandwidth, 3u,
        bw_payload, bw_words, NULL, 0u, NULL);
    if (result != NativeA630HfiOk) {
        return result;
    }

    result = native_a630_hfi_send(hfi, NativeA630HfiStageTest, 5u, NULL, 0u,
        NULL, 0u, NULL);
    if (result != NativeA630HfiOk) {
        return result;
    }
    hfi->completed = true;
    hfi->stage = NativeA630HfiStageComplete;
    return NativeA630HfiOk;
}

enum NativeA630HfiResult
NativeA630HfiExchange(struct NativeA630Hfi *hfi, uint32_t id,
    const uint32_t *payload, size_t payload_words, uint32_t *response,
    size_t response_capacity, size_t *response_words)
{
    if (hfi == NULL) {
        return NativeA630HfiNull;
    }
    if (hfi->poisoned) {
        return NativeA630HfiPoisoned;
    }
    if (!hfi->attempted || !hfi->completed) {
        return NativeA630HfiState;
    }
    return native_a630_hfi_exchange(hfi, id, payload, payload_words, response,
        response_capacity, response_words);
}
