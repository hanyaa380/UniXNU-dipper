/* SPDX-License-Identifier: MIT */
#include "NativeA630Hfi.h"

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
    SharedBytes = 0x4000,
    GmuBytes = 0x30000,
    DummyBytes = 4,
    QueueHeaderBytes = 48,
    QueueDataBytes = 0x1000,
    QueueWords = 1024,
    CommandQueue = 0,
    ResponseQueue = 1,
    QueueReadIndexOffset = 40,
    QueueWriteIndexOffset = 44,
    CommandHeader = 24,
    ResponseHeader = 24 + QueueHeaderBytes,
    AckId = 126,
    ErrorId = 100,
    G2hClrOffset = 0x5191u * 4u,
    G2hInfoOffset = 0x5192u * 4u,
    H2gSetOffset = 0x5194u * 4u,
    MaxRecordedCommands = 8,
    MaxRecordedPayload = 159,
    RecordedReply = 19
};

struct CommandRecord {
    uint32_t header;
    size_t words;
    uint32_t payload[MaxRecordedPayload];
};

struct Fixture {
    unsigned notify_fail;
    int timeout_at;
    int malformed_at;
    int stale_at;
    int firmware_error_at;
    int ack_error_at;
    uint32_t ack_error;
    uint32_t firmware_error_code;
    uint32_t version_reply;
    unsigned fatal;
    unsigned syncs;
    unsigned notify_writes;
    unsigned commands;
    struct CommandRecord record[MaxRecordedCommands];
};

_Alignas(4) static uint8_t gmu_window[GmuBytes];
_Alignas(4) static uint8_t dummy_window[DummyBytes];
_Alignas(4) static uint8_t shared[SharedBytes];
static struct Fixture *active_fixture;

static const struct NativeA630WindowView views[NativeA630WindowCount] = {
    [NativeA630WindowGcc] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowGpu] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowGpucc] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowGmu] = { gmu_window, sizeof(gmu_window) },
    [NativeA630WindowSmmu] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowPdc] = { dummy_window, sizeof(dummy_window) },
    [NativeA630WindowPdcSequence] = { dummy_window, sizeof(dummy_window) }
};

static const struct NativeA630HfiPerformanceLevel gpu_levels[] = {
    { 0u, 0u },
    { 257000000u, 64u },
    { 342000000u, 128u },
    { 414000000u, 192u },
    { 520000000u, 256u },
    { 596000000u, 320u },
    { 675000000u, 384u },
    { 710000000u, 416u }
};

static const struct NativeA630HfiPerformanceLevel gmu_levels[] = {
    { 0u, 0u },
    { 200000000u, 48u },
    { 400000000u, 128u }
};

static const struct NativeA630HfiBandwidth bandwidth = {
    .level_count = 1u,
    .cnoc_count = 3u,
    .ddr_count = 3u,
    .cnoc_wait_mask = 0x05u,
    .ddr_wait_mask = 0x07u,
    .cnoc_addresses = { 0x50034u, 0x5007cu, 0x5004cu, 0u, 0u, 0u },
    .cnoc_data = {
        { 0x40000000u, 0u, 0x40000000u, 0u, 0u, 0u },
        { 0x60000001u, 0x20000001u, 0x60000001u, 0u, 0u, 0u }
    },
    .ddr_addresses = { 0x50000u, 0x5005cu, 0x5000cu, 0u, 0u, 0u, 0u, 0u },
    .ddr_data = {
        { 0x40000000u, 0x40000000u, 0x40000000u, 0u, 0u, 0u, 0u, 0u }
    }
};

static uint32_t *
shared_word(uint32_t offset)
{
    return (uint32_t *)(void *)(shared + offset);
}

static uint32_t *
gmu_word(uint32_t offset)
{
    return (uint32_t *)(void *)(gmu_window + offset);
}

static uint32_t
queue_header(uint32_t queue)
{
    return CommandHeader + queue * QueueHeaderBytes;
}

static uint32_t
queue_data(uint32_t queue)
{
    return QueueDataBytes * (queue + 1u);
}

static int
memory_sync(void *cookie, const volatile void *base, size_t bytes)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    if (fixture == NULL || base != shared || bytes != SharedBytes) {
        return 1;
    }
    fixture->syncs++;
    return 0;
}

static int
fake_wait(void *cookie, uint32_t microseconds)
{
    (void)cookie;
    return microseconds == NativeA630HfiDefaultPollMicroseconds ? 0 : 1;
}

static int
append_response(struct Fixture *fixture, uint32_t header, uint32_t ret_header,
    uint32_t error, const uint32_t *payload, size_t payload_words)
{
    uint32_t queue = ResponseHeader;
    uint32_t read = *shared_word(queue + QueueReadIndexOffset);
    uint32_t write = *shared_word(queue + QueueWriteIndexOffset);
    uint32_t used = write >= read ? write - read : QueueWords - read + write;
    uint32_t words = 3u + (uint32_t)payload_words;
    uint32_t index;

    (void)fixture;
    if (payload_words > NativeA630HfiResponseWords || words > RecordedReply ||
        words > QueueWords - 1u - used) {
        return 1;
    }
    header = (header & ~0xff00u) | (words << 8);
    index = write;
    *shared_word(queue_data(ResponseQueue) + index * 4u) = header;
    index = (index + 1u) % QueueWords;
    *shared_word(queue_data(ResponseQueue) + index * 4u) = ret_header;
    index = (index + 1u) % QueueWords;
    *shared_word(queue_data(ResponseQueue) + index * 4u) = error;
    index = (index + 1u) % QueueWords;
    for (size_t at = 0; at < payload_words; at++) {
        *shared_word(queue_data(ResponseQueue) + index * 4u) = payload[at];
        index = (index + 1u) % QueueWords;
    }
    *shared_word(queue + QueueWriteIndexOffset) = index;
    return 0;
}

static int
append_error(struct Fixture *fixture, uint32_t code)
{
    uint32_t queue = ResponseHeader;
    uint32_t read = *shared_word(queue + QueueReadIndexOffset);
    uint32_t write = *shared_word(queue + QueueWriteIndexOffset);
    uint32_t used = write >= read ? write - read : QueueWords - read + write;
    uint32_t index = write;

    (void)fixture;
    if (2u > QueueWords - 1u - used) {
        return 1;
    }
    *shared_word(queue_data(ResponseQueue) + index * 4u) = (2u << 8) | ErrorId;
    index = (index + 1u) % QueueWords;
    *shared_word(queue_data(ResponseQueue) + index * 4u) = code;
    index = (index + 1u) % QueueWords;
    *shared_word(queue + QueueWriteIndexOffset) = index;
    return 0;
}

static int
append_malformed(struct Fixture *fixture)
{
    uint32_t queue = ResponseHeader;
    uint32_t read = *shared_word(queue + QueueReadIndexOffset);
    uint32_t write = *shared_word(queue + QueueWriteIndexOffset);
    uint32_t used = write >= read ? write - read : QueueWords - read + write;

    (void)fixture;
    if (1u > QueueWords - 1u - used) {
        return 1;
    }
    *shared_word(queue_data(ResponseQueue) + write * 4u) =
        (255u << 8) | AckId;
    *shared_word(queue + QueueWriteIndexOffset) = (write + 1u) % QueueWords;
    return 0;
}

static int
process_command(struct Fixture *fixture)
{
    uint32_t read = *shared_word(CommandHeader + QueueReadIndexOffset);
    uint32_t write = *shared_word(CommandHeader + QueueWriteIndexOffset);
    struct CommandRecord *record;
    uint32_t header;
    uint32_t sequence;
    uint32_t command_words;
    uint32_t reply_header;
    uint32_t ret_header;
    uint32_t payload[1];
    uint32_t index;
    unsigned command;

    if (read == write) {
        return 1;
    }
    if (fixture->commands >= MaxRecordedCommands) {
        fixture->fatal = 1;
        return 1;
    }
    record = &fixture->record[fixture->commands];
    header = *shared_word(queue_data(CommandQueue) + read * 4u);
    command_words = (header >> 8) & 0xffu;
    if (command_words == 0u || command_words > MaxRecordedPayload + 1u ||
        command_words > QueueWords) {
        fixture->fatal = 1;
        return 1;
    }
    record->header = header;
    record->words = command_words;
    index = read;
    for (uint32_t at = 1; at < command_words; at++) {
        index = (index + 1u) % QueueWords;
        record->payload[at - 1u] =
            *shared_word(queue_data(CommandQueue) + index * 4u);
    }
    index = (index + 1u) % QueueWords;
    *shared_word(CommandHeader + QueueReadIndexOffset) = index;
    command = fixture->commands++;
    if (fixture->timeout_at == (int)command) {
        return 1;
    }
    sequence = (header >> 20) & 0xfffu;
    reply_header = (sequence << 20) | AckId;
    ret_header = header;
    if (fixture->malformed_at == (int)command) {
        return append_malformed(fixture);
    }
    if (fixture->stale_at == (int)command) {
        uint32_t stale = (sequence + 1u) & 0xfffu;
        uint32_t stale_ret = (ret_header & ~(0xfffu << 20)) | (stale << 20);

        if (append_response(fixture, (stale << 20) | AckId, stale_ret, 0u,
            NULL, 0u) != 0) {
            fixture->fatal = 1;
            return 1;
        }
    }
    if (fixture->firmware_error_at == (int)command) {
        if (append_error(fixture, fixture->firmware_error_code) != 0) {
            fixture->fatal = 1;
            return 1;
        }
    }
    if ((header & 0xffu) == 1u) {
        payload[0] = fixture->version_reply;
        return append_response(fixture, reply_header, ret_header, 0u, payload,
            1u);
    }
    return append_response(fixture, reply_header, ret_header,
        fixture->ack_error_at == (int)command ? fixture->ack_error : 0u,
        NULL, 0u);
}

static int
write32(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint32_t value)
{
    struct Fixture *fixture = active_fixture;

    (void)cookie;
    if (window != NativeA630WindowGmu) {
        return 1;
    }
    if (offset == G2hClrOffset) {
        *gmu_word((uint32_t)offset) &= ~value;
        return 0;
    }
    if (offset == H2gSetOffset) {
        fixture->notify_writes++;
        if (fixture->notify_fail != 0u) {
            return 1;
        }
        if (process_command(fixture) != 0) {
            return 0;
        }
        *gmu_word(G2hInfoOffset) |= 1u;
        return 0;
    }
    *gmu_word((uint32_t)offset) = value;
    return 0;
}

static void
reset_state(struct Fixture *fixture)
{
    active_fixture = fixture;
    memset(fixture, 0, sizeof(*fixture));
    fixture->timeout_at = -1;
    fixture->malformed_at = -1;
    fixture->stale_at = -1;
    fixture->firmware_error_at = -1;
    fixture->ack_error_at = -1;
    memset(shared, 0, sizeof(shared));
    memset(gmu_window, 0, sizeof(gmu_window));
    *shared_word(4u) = CommandHeader + 3u * QueueHeaderBytes;
    *shared_word(8u) = CommandHeader / 4u;
    *shared_word(12u) = QueueHeaderBytes / 4u;
    *shared_word(16u) = 3u;
    *shared_word(20u) = 3u;
    for (uint32_t queue = 0; queue < 3u; queue++) {
        uint32_t header = queue_header(queue);

        *shared_word(header) = 1u;
        *shared_word(header + 4u) = 0x60009000u +
            QueueDataBytes * (queue + 1u);
        *shared_word(header + 8u) = (10u << 8) | (queue == 0u ? 0u :
            queue == 1u ? 4u : 5u);
        *shared_word(header + 12u) = QueueWords;
        *shared_word(header + 24u) = 1u;
        *shared_word(header + 28u) = 1u;
        *shared_word(header + 32u) = 1u;
    }
}

static void
bind_fixture(struct NativeA630IoStorage *storage, struct NativeA630Io *io,
    struct Fixture *fixture)
{
    reset_state(fixture);
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, views, storage, io) == 0);
    io->write32 = write32;
}

static struct NativeA630HfiConfig
config_for(struct Fixture *fixture, const struct NativeA630Io *io)
{
    return (struct NativeA630HfiConfig){
        .profile = &NativeA630DefaultProfile,
        .io = io,
        .shared = shared,
        .shared_bytes = sizeof(shared),
        .memory = {
            .cookie = fixture,
            .sync = memory_sync
        },
        .debug_iova = 0x60001000u,
        .debug_bytes = 0x4000u,
        .boot_state = 1u,
        .gpu_levels = gpu_levels,
        .gpu_count = sizeof(gpu_levels) / sizeof(gpu_levels[0]),
        .gmu_levels = gmu_levels,
        .gmu_count = sizeof(gmu_levels) / sizeof(gmu_levels[0]),
        .bandwidth = &bandwidth,
        .wait_cookie = fixture,
        .wait_us = fake_wait,
        .poll_budget = NativeA630HfiDefaultPollBudget
    };
}

static void
check_sequence(const struct Fixture *fixture, unsigned at, uint32_t id,
    size_t payload_words)
{
    const struct CommandRecord *record = &fixture->record[at];
    uint32_t sequence = at + 1u;
    uint32_t expected = (sequence << 20) |
        (((uint32_t)payload_words + 1u) << 8) | id;

    if (record->header != expected) {
        fprintf(stderr, "record %u header=%#x expected=%#x words=%zu\n", at,
            record->header, expected, record->words);
    }
    CHECK(record->header == expected);
    CHECK(record->words == payload_words + 1u);
}

static void
check_success_payloads(const struct Fixture *fixture)
{
    const uint32_t *payload;

    CHECK(fixture->commands == 5u && fixture->fatal == 0u);
    check_sequence(fixture, 0u, 0u, 4u);
    payload = fixture->record[0].payload;
    CHECK(payload[0] == 0u && payload[1] == 0x60001000u &&
        payload[2] == 0x4000u && payload[3] == 1u);
    check_sequence(fixture, 1u, 1u, 1u);
    CHECK(fixture->record[1].payload[0] == 0x100a0000u);
    check_sequence(fixture, 2u, 4u, 42u);
    payload = fixture->record[2].payload;
    CHECK(payload[0] == 8u && payload[1] == 3u);
    CHECK(payload[2] == 0u && payload[3] == 0u);
    CHECK(payload[4] == 64u && payload[5] == 257000u);
    CHECK(payload[16] == 416u && payload[17] == 710000u);
    CHECK(payload[18] == 0u && payload[33] == 0u);
    CHECK(payload[34] == 0u && payload[35] == 0u);
    CHECK(payload[36] == 48u && payload[37] == 200000u);
    CHECK(payload[38] == 128u && payload[39] == 400000u);
    CHECK(payload[40] == 0u && payload[41] == 0u);
    check_sequence(fixture, 3u, 3u, 159u);
    payload = fixture->record[3].payload;
    CHECK(payload[0] == 1u && payload[1] == 3u && payload[2] == 3u &&
        payload[3] == 0x05u && payload[4] == 0x07u);
    CHECK(payload[5] == 0x50034u && payload[10] == 0u);
    CHECK(payload[11] == 0x40000000u && payload[16] == 0u);
    CHECK(payload[17] == 0x60000001u && payload[18] == 0x20000001u);
    CHECK(payload[23] == 0x50000u && payload[25] == 0x5000cu);
    CHECK(payload[30] == 0u);
    CHECK(payload[31] == 0x40000000u && payload[158] == 0u);
    check_sequence(fixture, 4u, 5u, 0u);
}

static void
success_path(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Hfi hfi = {};
    struct NativeA630HfiConfig config;
    enum NativeA630HfiResult result;
    uint32_t oversized[160] = {};
    uint32_t response[1] = {};
    size_t response_words = 0;

    bind_fixture(&storage, &io, &fixture);
    fixture.version_reply = 0x11223344u;
    config = config_for(&fixture, &io);
    CHECK(NativeA630HfiStart(NULL, &config) == NativeA630HfiNull);
    CHECK(NativeA630HfiStart(&hfi, NULL) == NativeA630HfiNull);
    result = NativeA630HfiStart(&hfi, &config);
    if (result != NativeA630HfiOk) {
        fprintf(stderr, "start result=%d stage=%d commands=%u fatal=%u\n",
            (int)result, (int)hfi.stage, fixture.commands, fixture.fatal);
        fprintf(stderr, "g2h=%#x cmd-read=%u cmd-write=%u resp-read=%u resp-write=%u\n",
            *gmu_word(G2hInfoOffset),
            *shared_word(CommandHeader + QueueReadIndexOffset),
            *shared_word(CommandHeader + QueueWriteIndexOffset),
            *shared_word(ResponseHeader + QueueReadIndexOffset),
            *shared_word(ResponseHeader + QueueWriteIndexOffset));
    }
    CHECK(result == NativeA630HfiOk);
    CHECK(hfi.attempted && hfi.completed && !hfi.poisoned);
    CHECK(hfi.stage == NativeA630HfiStageComplete);
    CHECK(hfi.sequence == 5u && hfi.published_commands == 5u);
    CHECK(hfi.acknowledged_mask == ((1u << NativeA630HfiStageInit) |
        (1u << NativeA630HfiStageVersion) |
        (1u << NativeA630HfiStagePerformance) |
        (1u << NativeA630HfiStageBandwidth) |
        (1u << NativeA630HfiStageTest)));
    CHECK(hfi.version == fixture.version_reply);
    check_success_payloads(&fixture);
    CHECK(NativeA630HfiExchange(&hfi, 5u, NULL, 0u, response, 1u,
        &response_words) == NativeA630HfiOk);
    CHECK(fixture.commands == 6u && hfi.sequence == 6u);
    CHECK(response_words == 0u);
    CHECK(NativeA630HfiExchange(&hfi, 5u, oversized, 160u, NULL, 0u,
        NULL) == NativeA630HfiConfig);
    CHECK(NativeA630HfiExchange(&hfi, 256u, NULL, 0u, NULL, 0u,
        NULL) == NativeA630HfiConfig);
    CHECK(fixture.commands == 6u && hfi.sequence == 6u);
}

static void
skipped_messages(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Hfi hfi = {};
    struct NativeA630HfiConfig config;
    enum NativeA630HfiResult result;

    bind_fixture(&storage, &io, &fixture);
    fixture.stale_at = 0;
    fixture.firmware_error_at = 1;
    fixture.firmware_error_code = 0x9876u;
    config = config_for(&fixture, &io);
    result = NativeA630HfiStart(&hfi, &config);
    if (result != NativeA630HfiOk) {
        fprintf(stderr, "skipped start result=%d stage=%d commands=%u skipped=%u fatal=%u fw=%#x\n",
            (int)result, (int)hfi.stage, fixture.commands,
            hfi.skipped_messages, fixture.fatal, hfi.last_firmware_error);
    }
    CHECK(result == NativeA630HfiOk);
    CHECK(hfi.completed && !hfi.poisoned && hfi.skipped_messages == 2u);
    if (hfi.last_firmware_error != fixture.firmware_error_code) {
        fprintf(stderr, "last-error=%#x expected=%#x skipped=%u commands=%u\n",
            hfi.last_firmware_error, fixture.firmware_error_code,
            hfi.skipped_messages, fixture.commands);
    }
    CHECK(hfi.last_firmware_error == fixture.firmware_error_code);
    CHECK(fixture.commands == 5u);
}

static void
ack_error_poison(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Hfi hfi = {};
    struct NativeA630HfiConfig config;
    unsigned writes;

    bind_fixture(&storage, &io, &fixture);
    fixture.ack_error_at = 2;
    fixture.ack_error = 0x55u;
    config = config_for(&fixture, &io);
    CHECK(NativeA630HfiStart(&hfi, &config) == NativeA630HfiFirmwareError);
    CHECK(hfi.poisoned && !hfi.completed);
    CHECK(hfi.stage == NativeA630HfiStagePerformance);
    CHECK(hfi.published_commands == 3u && hfi.sequence == 3u);
    CHECK(hfi.last_firmware_error == fixture.ack_error);
    CHECK(hfi.acknowledged_mask == ((1u << NativeA630HfiStageInit) |
        (1u << NativeA630HfiStageVersion)));
    writes = fixture.notify_writes;
    CHECK(NativeA630HfiStart(&hfi, &config) == NativeA630HfiPoisoned);
    CHECK(fixture.notify_writes == writes && shared == hfi.shared);
}

static void
notify_failure_poison(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Hfi hfi = {};
    struct NativeA630HfiConfig config;

    bind_fixture(&storage, &io, &fixture);
    fixture.notify_fail = 1u;
    config = config_for(&fixture, &io);
    CHECK(NativeA630HfiStart(&hfi, &config) == NativeA630HfiNotify);
    CHECK(hfi.poisoned && hfi.stage == NativeA630HfiStageInit);
    CHECK(hfi.published_commands == 1u && fixture.commands == 0u);
    CHECK(NativeA630HfiStart(&hfi, &config) == NativeA630HfiPoisoned);
}

static void
timeout_poison(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Hfi hfi = {};
    struct NativeA630HfiConfig config;

    bind_fixture(&storage, &io, &fixture);
    fixture.timeout_at = 1;
    config = config_for(&fixture, &io);
    config.poll_budget = 8u;
    CHECK(NativeA630HfiStart(&hfi, &config) == NativeA630HfiTimeout);
    CHECK(hfi.poisoned && hfi.stage == NativeA630HfiStageVersion);
    CHECK(hfi.published_commands == 2u && hfi.poll_reads == 9u);
    CHECK(NativeA630HfiStart(&hfi, &config) == NativeA630HfiPoisoned);
}

static void
malformed_queue_and_reply(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Hfi hfi = {};
    struct NativeA630HfiConfig config;

    bind_fixture(&storage, &io, &fixture);
    config = config_for(&fixture, &io);
    *shared_word(CommandHeader + 12u) = QueueWords - 1u;
    CHECK(NativeA630HfiStart(&hfi, &config) == NativeA630HfiQueue);
    CHECK(!hfi.attempted && !hfi.poisoned && fixture.commands == 0u);
    *shared_word(CommandHeader + 12u) = QueueWords;
    reset_state(&fixture);
    fixture.malformed_at = 0;
    hfi = (struct NativeA630Hfi){};
    CHECK(NativeA630HfiStart(&hfi, &config) == NativeA630HfiCorrupt);
    CHECK(hfi.poisoned && hfi.stage == NativeA630HfiStageInit);
    CHECK(hfi.published_commands == 1u && fixture.commands == 1u);
}

static void
ring_wrap(void)
{
    struct NativeA630IoStorage storage = {};
    struct NativeA630Io io = {};
    struct Fixture fixture = {};
    struct NativeA630Hfi hfi = {};
    struct NativeA630HfiConfig config;

    bind_fixture(&storage, &io, &fixture);
    *shared_word(CommandHeader + QueueReadIndexOffset) = QueueWords - 4u;
    *shared_word(CommandHeader + QueueWriteIndexOffset) = QueueWords - 4u;
    config = config_for(&fixture, &io);
    CHECK(NativeA630HfiStart(&hfi, &config) == NativeA630HfiOk);
    CHECK(fixture.commands == 5u && !fixture.fatal);
    check_success_payloads(&fixture);
}

int
main(void)
{
    success_path();
    skipped_messages();
    ack_error_poison();
    notify_failure_poison();
    timeout_poison();
    malformed_queue_and_reply();
    ring_wrap();
    puts("PASS: A630 legacy HFI v1 start order, ACKs, rollback and ring wrap");
    return 0;
}
