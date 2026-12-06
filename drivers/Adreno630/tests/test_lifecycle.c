/* SPDX-License-Identifier: MIT */
#include "NativeA630Lifecycle.h"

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
    GccAppsVote0 = 0x52004u,
    GccGpuCfgAhb = 0x71004u,
    GccGpuMemnocGfx = 0x7100cu,
    GccGpuSnocDvmGfx = 0x71018u,
    GccGpll0Mode = 0x0000u,
    GccGpll0L = 0x0004u,
    GccGpll0User = 0x000cu,
    GccGpll0Frac = 0x0038u,
    GpuccGxGdscr = 0x100cu,
    GpuccCxGdscr = 0x106cu,
    GpuccCxGdscHwctrl = 0x1540u,
    GpuccCxGmuCbcr = 0x1098u,
    GpuccCxoCbcr = 0x109cu,
    GpuccGmuRcgCmd = 0x1120u,
    GpuccGmuRcgCfg = 0x1124u,
    GmuResetOffset = 0x5000u * 4u,
    GmuCounterLo = 0x5088u * 4u,
    GmuFwInitOffset = 0x501cu * 4u,
    GmuHfiStatusOffset = 0x5180u * 4u,
    GmuBootSlumberOption = 0x23f8u * 4u,
    GmuGxVoteIndex = 0x23f9u * 4u,
    GmuMxVoteIndex = 0x23fau * 4u,
    GmuGxGdscrAlias = 0x9c03u * 4u,
    GmuSptpracControl = 0x0081u * 4u,
    GmuSptpracStatus = 0x50d0u * 4u,
    GmuRpmhPowerState = 0x50ecu * 4u,
    G2hInterruptInfo = 0x5192u * 4u,
    G2hIntrInfoOffset = 0x5192u * 4u,
    RsccBusyOffset = 0x23000u + 0x101u * 4u,
    PdcEnableOffset = 0x1140u * 4u,
    SmmuGr1 = 0x1000u,
    SmmuContextOffset = 0x6000u,
    SmmuRows = 4u,
    SmmuTablePages = 32u,
    SmmuTablePhysical = 0x60000000u,
    SmmuMappingPhysical = 0x80000000u,
    SmmuMappingIova = 0x10000000u,
    SmmuFaultS2cr = 0x00020000u,
    SmmuSmrValid = 1u << 31,
    CbcrEnable = 1u << 0,
    CbcrOff = 1u << 31,
    GdscPowerOn = 1u << 31,
    GdscrSwCollapse = 1u << 0,
    RcgCmdUpdate = 1u << 0,
    RcgCmdRootOff = 1u << 31,
    HfiBase = 0x9000u,
    HfiTableBytes = 24u,
    HfiQueueHeaderBytes = 48u,
    HfiQueueDataBytes = 0x1000u,
    HfiQueueWords = 1024u,
    HfiCommandQueue = 0u,
    HfiResponseQueue = 1u,
    HfiQueueReadIndexOffset = 40u,
    HfiQueueWriteIndexOffset = 44u,
    HfiAckId = 126u,
    HfiMaxCommands = 5u,
    GxBootSlumberAck = 1u << 30,
    GxSptpracEnable = 0x778000u,
    StepBoot = 1,
    StepSmmu,
    StepStartCp,
    StepRender,
    StepPublish,
    StepStopCp,
    StepCount = 12
};

_Alignas(4) static uint8_t gcc_window[0x1f0000];
_Alignas(4) static uint8_t gpu[0x40000];
_Alignas(4) static uint8_t gpucc[0x9000];
_Alignas(4) static uint8_t gmu_window[0x30000];
_Alignas(4096) static uint8_t smmu[0x10000];
_Alignas(4) static uint8_t pdc[0x10000];
_Alignas(4) static uint8_t sequence[0x10000];
_Alignas(4) static uint8_t gmu_firmware[NativeA630GmuFirmwareBytes];
_Alignas(4) static uint8_t sqe_firmware[NativeA630SqeFirmwareBytes];
_Alignas(4) static uint8_t zap_mdt_firmware[NativeA630ZapMdtBytes];
_Alignas(4) static uint8_t zap_b02_firmware[NativeA630ZapB02Bytes];
_Alignas(4) static uint8_t dma_block[0x10000];
_Alignas(4096) static uint64_t smmu_tables[SmmuTablePages * 512];
static const struct NativeA630HfiPerformanceLevel hfi_gpu_levels[] = {
    { 0u, 0u },
    { 257000000u, 64u },
    { 342000000u, 128u },
    { 414000000u, 192u },
    { 520000000u, 256u },
    { 596000000u, 320u },
    { 675000000u, 384u },
    { 710000000u, 416u }
};
static const struct NativeA630HfiPerformanceLevel hfi_gmu_levels[] = {
    { 0u, 0u },
    { 200000000u, 48u },
    { 400000000u, 128u }
};
static const struct NativeA630HfiBandwidth hfi_bandwidth = {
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
static struct NativeA630Gmu gmu_state;
static struct NativeA630IoStorage smmu_io_storage;
static struct NativeA630Io smmu_io;

struct Fixture {
    int steps[StepCount];
    size_t count;
    int fail_step;
    struct NativeA630GmuBoot *gmu_boot;
    struct NativeA630GxRail *gx;
    struct NativeA630Hfi *hfi;
    bool answer_init;
    bool answer_hfi;
    bool hfi_smmu_order;
    unsigned hfi_commands;
    unsigned hfi_drop_at;
    unsigned hfi_fatal;
    uint32_t hfi_ids[HfiMaxCommands];
    size_t releases;
    size_t smmu_acquires;
    size_t smmu_publishes;
    size_t smmu_releases;
    bool smmu_stop_phase;
    bool smmu_stop_saw_gmu_running;
    bool gx_start_ack;
    bool gx_sptprac_on;
    bool gx_stop_saw_gmu_running;
};

static const struct NativeA630WindowView views[NativeA630WindowCount] = {
    [NativeA630WindowGcc] = { gcc_window, sizeof(gcc_window) },
    [NativeA630WindowGpu] = { gpu, sizeof(gpu) },
    [NativeA630WindowGpucc] = { gpucc, sizeof(gpucc) },
    [NativeA630WindowGmu] = { gmu_window, sizeof(gmu_window) },
    [NativeA630WindowSmmu] = { smmu, sizeof(smmu) },
    [NativeA630WindowPdc] = { pdc, sizeof(pdc) },
    [NativeA630WindowPdcSequence] = { sequence, sizeof(sequence) }
};

static uint32_t *
word(uint8_t *base, uint32_t offset)
{
    return (uint32_t *)(void *)(base + offset);
}

static uint32_t *
hfi_word(uint32_t offset)
{
    return word(dma_block, HfiBase + offset);
}

static uint32_t
hfi_queue_header(uint32_t queue)
{
    return HfiTableBytes + queue * HfiQueueHeaderBytes;
}

static uint32_t
hfi_queue_data(uint32_t queue)
{
    return HfiQueueDataBytes * (queue + 1u);
}

static int
hfi_append_ack(struct Fixture *fixture, uint32_t command_header)
{
    uint32_t header = hfi_queue_header(HfiResponseQueue);
    uint32_t read = *hfi_word(header + HfiQueueReadIndexOffset);
    uint32_t write = *hfi_word(header + HfiQueueWriteIndexOffset);
    uint32_t used = write >= read ? write - read :
        HfiQueueWords - read + write;
    uint32_t id = command_header & 0xffu;
    uint32_t payload_words = id == 1u ? 1u : 0u;
    uint32_t words = 3u + payload_words;
    uint32_t sequence = (command_header >> 20) & 0xfffu;
    uint32_t index = write;

    if (words > HfiQueueWords - 1u - used) {
        fixture->hfi_fatal = 1u;
        return 1;
    }
    *hfi_word(hfi_queue_data(HfiResponseQueue) + index * 4u) =
        (sequence << 20) | (words << 8) | HfiAckId;
    index = (index + 1u) % HfiQueueWords;
    *hfi_word(hfi_queue_data(HfiResponseQueue) + index * 4u) =
        command_header;
    index = (index + 1u) % HfiQueueWords;
    *hfi_word(hfi_queue_data(HfiResponseQueue) + index * 4u) = 0u;
    index = (index + 1u) % HfiQueueWords;
    if (payload_words != 0u) {
        *hfi_word(hfi_queue_data(HfiResponseQueue) + index * 4u) =
            0x100a0000u;
        index = (index + 1u) % HfiQueueWords;
    }
    *hfi_word(header + HfiQueueWriteIndexOffset) = index;
    *word(gmu_window, G2hIntrInfoOffset) = 1u;
    return 0;
}

static int
hfi_process_command(struct Fixture *fixture)
{
    uint32_t header_at = hfi_queue_header(HfiCommandQueue);
    uint32_t read = *hfi_word(header_at + HfiQueueReadIndexOffset);
    uint32_t write = *hfi_word(header_at + HfiQueueWriteIndexOffset);
    uint32_t header;
    uint32_t words;
    uint32_t index;
    unsigned ordinal;

    if (read == write) {
        return 0;
    }
    header = *hfi_word(hfi_queue_data(HfiCommandQueue) + read * 4u);
    words = (header >> 8) & 0xffu;
    if (words == 0u || words > 160u || words > HfiQueueWords ||
        fixture->hfi_commands >= HfiMaxCommands) {
        fixture->hfi_fatal = 1u;
        return 1;
    }
    ordinal = ++fixture->hfi_commands;
    fixture->hfi_ids[ordinal - 1u] = header & 0xffu;
    index = (read + words) % HfiQueueWords;
    *hfi_word(header_at + HfiQueueReadIndexOffset) = index;
    if (fixture->hfi_drop_at == ordinal) {
        return 0;
    }
    return hfi_append_ack(fixture, header);
}

static int
record(struct Fixture *fixture, int step)
{
    if (fixture->count < StepCount) {
        fixture->steps[fixture->count++] = step;
    }
    return fixture->fail_step == step ? -step : 0;
}

static int
fake_wait(void *cookie, uint32_t microseconds)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    (void)microseconds;
    *word(gcc_window, GccGpuMemnocGfx) &= ~CbcrOff;
    *word(gcc_window, GccGpuSnocDvmGfx) &= ~CbcrOff;
    *word(gpucc, GpuccCxoCbcr) &= ~CbcrOff;
    *word(gpucc, GpuccCxGmuCbcr) &= ~CbcrOff;
    if ((*word(gpucc, GpuccCxGdscr) & GdscrSwCollapse) == 0) {
        *word(gpucc, GpuccCxGdscHwctrl) |= GdscPowerOn;
    }
    *word(gpucc, GpuccGmuRcgCmd) &= ~(RcgCmdUpdate | RcgCmdRootOff);
    (*word(gmu_window, GmuCounterLo))++;
    if (fixture->gmu_boot != NULL &&
        fixture->gmu_boot->phase == NativeA630GmuBootPhaseFirmwareInit &&
        fixture->answer_init) {
        *word(gmu_window, GmuFwInitOffset) =
            fixture->gmu_boot->init_want;
    }
    if (fixture->gmu_boot != NULL &&
        fixture->gmu_boot->phase == NativeA630GmuBootPhaseHfi &&
        fixture->answer_hfi) {
        *word(gmu_window, GmuHfiStatusOffset) = 1u;
    }
    if (fixture->gx != NULL) {
        uint32_t option = *word(gmu_window, GmuBootSlumberOption);

        if (fixture->gx->phase == NativeA630GxPhaseOob) {
            if (fixture->gx_start_ack) {
                *word(gmu_window, G2hInterruptInfo) |= GxBootSlumberAck;
            }
            *word(gmu_window, GmuGxGdscrAlias) =
                option == 1u ? GdscrSwCollapse : GdscPowerOn;
        }
        if (option == 1u) {
            fixture->gx_stop_saw_gmu_running |=
                fixture->gmu_boot != NULL && fixture->gmu_boot->running;
            *word(gmu_window, GmuRpmhPowerState) = 0x0fu;
            *word(gpucc, GpuccGxGdscr) = GdscrSwCollapse;
        }
        if (fixture->gx->phase == NativeA630GxPhaseSptprac &&
            fixture->gx_sptprac_on &&
            *word(gmu_window, GmuSptpracControl) == GxSptpracEnable) {
            *word(gmu_window, GmuSptpracStatus) = 0x28u;
        }
        if (fixture->gx->phase == NativeA630GxPhaseSlumber) {
            *word(gmu_window, GmuSptpracStatus) = 0x04u;
        }
    }
    return 0;
}

static int
prepare_memory(void *cookie, const struct NativeA630Profile *profile,
    struct NativeA630GmuMemory *memory)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    if (profile == NULL || memory == NULL) {
        return 1;
    }
    *memory = (struct NativeA630GmuMemory){
        .hfi = dma_block + 0x9000,
        .hfi_bytes = profile->gmu_hfi_bytes,
        .log = dma_block + 0x5000,
        .log_bytes = NativeA630GmuLogBytes
    };
    return record(fixture, StepBoot);
}

static int
flush_memory(void *cookie, const volatile void *base, size_t bytes)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    (void)bytes;
    if (fixture == NULL || base != dma_block + HfiBase) {
        return 0;
    }
    if (fixture->hfi != NULL) {
        return hfi_process_command(fixture);
    }
    return 0;
}

static int
release_memory(void *cookie)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->releases++;
    return 0;
}

static int
acquire_smmu_tables(void *cookie, size_t minimum_pages,
    struct NativeA630SmmuTablePool *pool)
{
    struct Fixture *fixture = (struct Fixture *)cookie;
    int status = record(fixture, StepSmmu);

    fixture->smmu_acquires++;
    fixture->hfi_smmu_order = fixture->hfi != NULL &&
        fixture->hfi->completed;
    if (status != 0 || pool == NULL || minimum_pages > SmmuTablePages) {
        return status != 0 ? status : 1;
    }
    *pool = (struct NativeA630SmmuTablePool){
        .tables = smmu_tables,
        .physical = SmmuTablePhysical,
        .capacity_pages = SmmuTablePages
    };
    return 0;
}

static int
publish_smmu_tables(void *cookie, const struct NativeA630SmmuTablePool *pool,
    size_t table_pages)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->smmu_publishes++;
    return pool == NULL || pool->tables != smmu_tables ||
        pool->physical != SmmuTablePhysical || table_pages == 0 ||
        table_pages > pool->capacity_pages;
}

static int
release_smmu_tables(void *cookie, const struct NativeA630SmmuTablePool *pool)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->smmu_releases++;
    return pool == NULL || pool->tables != smmu_tables ||
        pool->physical != SmmuTablePhysical;
}

static int
smmu_barrier(void *cookie)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    if (fixture->smmu_stop_phase && fixture->gmu_boot != NULL) {
        fixture->smmu_stop_saw_gmu_running |=
            fixture->gmu_boot->running;
    }
    return 0;
}

static int
smmu_write32(void *cookie, enum NativeA630WindowKind window, size_t offset,
    uint32_t value)
{
    (void)cookie;
    if (window != NativeA630WindowSmmu || (offset & 3u) != 0 ||
        offset > sizeof(smmu) || sizeof(smmu) - offset < sizeof(uint32_t)) {
        return 1;
    }
    if (offset == SmmuContextOffset + 0x58 || offset == 0x48) {
        *word(smmu, (uint32_t)offset) &= ~value;
    } else {
        *word(smmu, (uint32_t)offset) = value;
    }
    return 0;
}

static int
start_cp(void *cookie) { return record((struct Fixture *)cookie, StepStartCp); }
static int
render(void *cookie) { return record((struct Fixture *)cookie, StepRender); }
static int
publish(void *cookie) { return record((struct Fixture *)cookie, StepPublish); }
static int
stop_cp(void *cookie)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    fixture->smmu_stop_phase = true;
    return record(fixture, StepStopCp);
}

static void
reset_hardware(void)
{
    static const uint8_t gmu_tail[] = { 211, 97, 102, 10 };
    static const uint8_t sqe_tail[] = { 230, 191, 25, 70 };
    static const uint8_t zap_mdt_tail[] = { 250, 218, 12, 109 };
    static const uint8_t zap_b02_tail[] = { 150, 142, 132, 150 };

    memset(gcc_window, 0, sizeof(gcc_window));
    memset(gpu, 0, sizeof(gpu));
    memset(gpucc, 0, sizeof(gpucc));
    memset(gmu_window, 0x5a, sizeof(gmu_window));
    memset(smmu, 0, sizeof(smmu));
    memset(pdc, 0, sizeof(pdc));
    memset(sequence, 0, sizeof(sequence));
    memset(dma_block, 0, sizeof(dma_block));
    memset(smmu_tables, 0, sizeof(smmu_tables));
    memset(gmu_firmware, 0, sizeof(gmu_firmware));
    memset(sqe_firmware, 0, sizeof(sqe_firmware));
    memset(zap_mdt_firmware, 0, sizeof(zap_mdt_firmware));
    memset(zap_b02_firmware, 0, sizeof(zap_b02_firmware));
    memcpy(gmu_firmware + sizeof(gmu_firmware) - sizeof(gmu_tail), gmu_tail,
        sizeof(gmu_tail));
    memcpy(sqe_firmware + sizeof(sqe_firmware) - sizeof(sqe_tail), sqe_tail,
        sizeof(sqe_tail));
    memcpy(zap_mdt_firmware + sizeof(zap_mdt_firmware) - sizeof(zap_mdt_tail),
        zap_mdt_tail, sizeof(zap_mdt_tail));
    memcpy(zap_b02_firmware + sizeof(zap_b02_firmware) - sizeof(zap_b02_tail),
        zap_b02_tail, sizeof(zap_b02_tail));

    *word(gcc_window, GccAppsVote0) = (1u << 15) | (1u << 16);
    *word(gcc_window, GccGpuCfgAhb) = CbcrEnable;
    *word(gcc_window, GccGpuMemnocGfx) = CbcrOff;
    *word(gcc_window, GccGpuSnocDvmGfx) = CbcrOff;
    *word(gcc_window, GccGpll0Mode) = 1u << 31;
    *word(gcc_window, GccGpll0L) = 31u;
    *word(gcc_window, GccGpll0User) = 1u << 8;
    *word(gcc_window, GccGpll0Frac) = 0x4000u;
    *word(gpucc, GpuccGxGdscr) = GdscrSwCollapse;
    *word(gpucc, GpuccCxGdscr) = GdscrSwCollapse;
    *word(gpucc, GpuccCxGmuCbcr) = CbcrOff;
    *word(gpucc, GpuccCxoCbcr) = CbcrOff;
    *word(gmu_window, GmuResetOffset) = 1u;
    *word(gmu_window, GmuCounterLo) = 0x1000u;
    *word(gmu_window, RsccBusyOffset) = 0u;
    *word(gmu_window, G2hInterruptInfo) = 0u;
    *word(pdc, PdcEnableOffset) = 1u;
    *word(smmu, 0x20) = (1u << 30) | (1u << 27) | (4u << 9) | SmmuRows;
    *word(smmu, 0x24) = 0x10000000u | SmmuRows;
    *word(smmu, 0x28) = 0x1433u;
    *word(smmu, 0x00) = 0x436u;
    *word(smmu, 0x48) = 0;
    for (uint32_t slot = 0; slot < SmmuRows; slot++) {
        *word(smmu, 0x800u + 4u * slot) = 0;
        *word(smmu, 0xc00u + 4u * slot) = SmmuFaultS2cr;
    }
    *word(smmu, SmmuGr1 + 4u * NativeA630GpuContextBank) = 0;
    *word(smmu, SmmuContextOffset) = 0;
    CHECK(NativeA630IoBind(&NativeA630DefaultProfile, views,
        &smmu_io_storage, &smmu_io) == 0);
    smmu_io.write32 = smmu_write32;
}

static struct NativeA630BringupConfig
make_config(struct NativeA630Lifecycle *lifecycle,
    const struct NativeA630FirmwareImages *images, struct Fixture *fixture)
{
    struct NativeA630BringupConfig config = {
        .profile = &NativeA630DefaultProfile,
        .board = {},
        .core = {
            .cookie = fixture,
            .start_command_processor = start_cp,
            .render_known_image = render,
            .publish_user_client = publish,
            .stop_command_processor = stop_cp
        },
        .firmware = *images
    };

    CHECK(NativeA630LifecycleBoardOps(lifecycle, &config.board) == 0);
    return config;
}

static struct NativeA630SmmuConfig
make_smmu_config(struct Fixture *fixture)
{
    static const ArmSmmu4KRange range = {
        .iova = SmmuMappingIova,
        .physical = SmmuMappingPhysical,
        .bytes = 4096,
        .permissions = ArmSmmu4KRead | ArmSmmu4KWrite,
        .writeback = 0,
        .shareability = 3
    };

    return (struct NativeA630SmmuConfig){
        .profile = &NativeA630DefaultProfile,
        .memory = {
            .cookie = fixture,
            .acquire = acquire_smmu_tables,
            .publish = publish_smmu_tables,
            .release = release_smmu_tables
        },
        .io = {
            .io = &smmu_io,
            .barrier_cookie = fixture,
            .barrier = smmu_barrier
        },
        .ranges = &range,
        .range_count = 1,
        .table_capacity_pages = SmmuTablePages,
        .asid = NativeA630GpuContextBank,
        .poll_budget = NativeA630SmmuDefaultPollBudget,
        .coherent_walk = 1
    };
}

static struct NativeA630HfiConfig
make_hfi_config(void)
{
    return (struct NativeA630HfiConfig){
        .debug_iova = 0x60001000u,
        .debug_bytes = 0x4000u,
        .boot_state = 1u,
        .gpu_levels = hfi_gpu_levels,
        .gpu_count = sizeof(hfi_gpu_levels) / sizeof(hfi_gpu_levels[0]),
        .gmu_levels = hfi_gmu_levels,
        .gmu_count = sizeof(hfi_gmu_levels) / sizeof(hfi_gmu_levels[0]),
        .bandwidth = &hfi_bandwidth,
        .poll_budget = NativeA630HfiDefaultPollBudget
    };
}

int
main(void)
{
    struct Fixture fixture = {};
    struct NativeA630Board board = {};
    struct NativeA630GmuBoot gmu_boot = {};
    struct NativeA630GxRail gx_state = {};
    struct NativeA630Hfi hfi_state = {};
    struct NativeA630Smmu smmu_state = {};
    struct NativeA630HfiConfig hfi_config;
    struct NativeA630SmmuConfig smmu_config;
    struct NativeA630Lifecycle lifecycle = {};
    struct NativeA630BringupState state = {};
    struct NativeA630FirmwareImages images = {
        .gmu = gmu_firmware,
        .gmu_bytes = sizeof(gmu_firmware),
        .sqe = sqe_firmware,
        .sqe_bytes = NativeA630SqeFirmwareBytes,
        .zap_mdt = zap_mdt_firmware,
        .zap_mdt_bytes = NativeA630ZapMdtBytes,
        .zap_b02 = zap_b02_firmware,
        .zap_b02_bytes = NativeA630ZapB02Bytes
    };
    struct NativeA630BringupConfig config;
    uint32_t before_memnoc;
    uint32_t before_snoc;
    uint32_t before_cx_gmu;
    uint32_t before_cxo;
    uint32_t before_gdscr;

    CHECK(NativeA630LifecycleBoardOps(NULL, &config.board) != 0);
    CHECK(NativeA630LifecycleBoardOps(&lifecycle, NULL) != 0);

    reset_hardware();
    hfi_config = make_hfi_config();
    smmu_config = make_smmu_config(&fixture);
    lifecycle = (struct NativeA630Lifecycle){
        .board = &board,
        .gmu = &gmu_state,
        .gmu_boot = &gmu_boot,
        .gx = &gx_state,
        .hfi = &hfi_state,
        .hfi_config = hfi_config,
        .smmu = &smmu_state,
        .smmu_config = &smmu_config,
        .gmu_memory = {
            .cookie = &fixture,
            .prepare = prepare_memory,
            .flush = flush_memory,
            .release = release_memory
        },
        .profile = &NativeA630DefaultProfile,
        .firmware = &images,
        .views = views,
        .wait_cookie = &fixture,
        .wait_us = fake_wait
    };
    fixture.gmu_boot = &gmu_boot;
    fixture.gx = &gx_state;
    fixture.hfi = &hfi_state;
    fixture.answer_init = true;
    fixture.answer_hfi = true;
    fixture.gx_start_ack = true;
    fixture.gx_sptprac_on = true;
    config = make_config(&lifecycle, &images, &fixture);
    {
        int status = NativeA630BringupStart(&state, &config);

        if (status != 0) {
            fprintf(stderr, "bringup status=%d board=%d gmu=%d gmu_boot=%d phase=%d steps=%zu\n",
                status, (int)board.result, (int)gmu_state.result,
                (int)gmu_boot.result, (int)gmu_boot.phase, fixture.count);
        }
        CHECK(status == 0);
    }
    CHECK(state.ready && state.phase == NativeA630PhaseReady);
    CHECK(board.reserved && gmu_state.qualified);
    CHECK(gx_state.attempted && gx_state.active &&
        gx_state.phase == NativeA630GxPhaseOn);
    CHECK(gmu_boot.running && gmu_boot.hfi_started &&
        gmu_boot.phase == NativeA630GmuBootPhaseRunning);
    CHECK(*word(gmu_window, GmuGxVoteIndex) == NativeA630GxVoteIndex);
    CHECK(*word(gmu_window, GmuMxVoteIndex) == NativeA630MxVoteIndex);
    CHECK(hfi_state.completed && !hfi_state.poisoned);
    CHECK(hfi_state.sequence == 5u && fixture.hfi_commands == 5u);
    CHECK(fixture.hfi_ids[0] == 0u && fixture.hfi_ids[1] == 1u &&
        fixture.hfi_ids[2] == 4u && fixture.hfi_ids[3] == 3u &&
        fixture.hfi_ids[4] == 5u && fixture.hfi_fatal == 0u);
    CHECK(fixture.hfi_smmu_order);
    CHECK(fixture.count == 5);
    CHECK(fixture.steps[0] == StepBoot && fixture.steps[1] == StepSmmu &&
        fixture.steps[2] == StepStartCp && fixture.steps[3] == StepRender &&
        fixture.steps[4] == StepPublish);
    CHECK(NativeA630BringupStop(&state, &config) == 0);
    CHECK(!board.reserved && board.quiesced && !state.ready);
    CHECK(!gmu_boot.running && !gmu_boot.memory_prepared &&
        fixture.releases == 1);
    CHECK(!gx_state.active && !gx_state.registers_changed &&
        gx_state.phase == NativeA630GxPhaseOff);
    CHECK(fixture.gx_stop_saw_gmu_running);
    CHECK(fixture.steps[5] == StepStopCp);
    CHECK(smmu_state.attempted && smmu_state.disabled &&
        !smmu_state.attached && !smmu_state.programmed &&
        smmu_state.tables_retained && !smmu_state.poisoned);
    CHECK(fixture.smmu_acquires == 1 && fixture.smmu_publishes == 1 &&
        fixture.smmu_releases == 0);
    CHECK(fixture.smmu_stop_saw_gmu_running);
    CHECK(*word(smmu, 0x800u + 4u * NativeA630GpuSmmuSlot) ==
        (SmmuSmrValid | NativeA630DefaultProfile.gpu_stream));
    CHECK(*word(smmu, 0xc00u + 4u * NativeA630GpuSmmuSlot) == SmmuFaultS2cr);
    CHECK(*word(smmu, SmmuContextOffset) == 0);

    fixture = (struct Fixture){};
    board = (struct NativeA630Board){};
    gmu_state = (struct NativeA630Gmu){};
    gmu_boot = (struct NativeA630GmuBoot){};
    gx_state = (struct NativeA630GxRail){};
    hfi_state = (struct NativeA630Hfi){};
    smmu_state = (struct NativeA630Smmu){};
    state = (struct NativeA630BringupState){};
    reset_hardware();
    smmu_config = make_smmu_config(&fixture);
    *word(gmu_window, GmuResetOffset) = 0;
    fixture.gmu_boot = &gmu_boot;
    fixture.gx = &gx_state;
    fixture.hfi = &hfi_state;
    before_memnoc = *word(gcc_window, GccGpuMemnocGfx);
    before_snoc = *word(gcc_window, GccGpuSnocDvmGfx);
    before_cx_gmu = *word(gpucc, GpuccCxGmuCbcr);
    before_cxo = *word(gpucc, GpuccCxoCbcr);
    before_gdscr = *word(gpucc, GpuccCxGdscr);
    config = make_config(&lifecycle, &images, &fixture);
    CHECK(NativeA630BringupStart(&state, &config) == NativeA630GmuPrecondition);
    CHECK(!state.ready && state.failed && state.quiesced);
    CHECK(fixture.count == 0 && !board.reserved && board.quiesced);
    CHECK((*word(gcc_window, GccGpuMemnocGfx) & CbcrEnable) ==
        (before_memnoc & CbcrEnable));
    CHECK((*word(gcc_window, GccGpuSnocDvmGfx) & CbcrEnable) ==
        (before_snoc & CbcrEnable));
    CHECK((*word(gpucc, GpuccCxGmuCbcr) & CbcrEnable) ==
        (before_cx_gmu & CbcrEnable));
    CHECK((*word(gpucc, GpuccCxoCbcr) & CbcrEnable) ==
        (before_cxo & CbcrEnable));
    CHECK(*word(gpucc, GpuccCxGdscr) == before_gdscr);

    fixture = (struct Fixture){};
    board = (struct NativeA630Board){};
    gmu_state = (struct NativeA630Gmu){};
    gmu_boot = (struct NativeA630GmuBoot){};
    gx_state = (struct NativeA630GxRail){};
    hfi_state = (struct NativeA630Hfi){};
    smmu_state = (struct NativeA630Smmu){};
    state = (struct NativeA630BringupState){};
    reset_hardware();
    smmu_config = make_smmu_config(&fixture);
    fixture.gmu_boot = &gmu_boot;
    fixture.gx = &gx_state;
    fixture.hfi = &hfi_state;
    fixture.answer_init = true;
    fixture.answer_hfi = true;
    fixture.gx_start_ack = true;
    fixture.gx_sptprac_on = true;
    fixture.fail_step = StepSmmu;
    config = make_config(&lifecycle, &images, &fixture);
    CHECK(NativeA630BringupStart(&state, &config) == NativeA630SmmuMemory);
    CHECK(state.failed && state.quiesced && !state.ready);
    CHECK(!gmu_boot.running && !gmu_boot.memory_prepared);
    CHECK(!gx_state.active && !gx_state.registers_changed &&
        gx_state.phase == NativeA630GxPhaseOff);
    CHECK(fixture.gx_stop_saw_gmu_running);
    CHECK(fixture.releases == 1 && !board.reserved && board.quiesced);
    CHECK(fixture.smmu_acquires == 1 && fixture.smmu_publishes == 0 &&
        fixture.smmu_releases == 0 && !smmu_state.prepared);
    CHECK(*word(gmu_window, GmuResetOffset) == 1u);

    fixture = (struct Fixture){};
    board = (struct NativeA630Board){};
    gmu_state = (struct NativeA630Gmu){};
    gmu_boot = (struct NativeA630GmuBoot){};
    gx_state = (struct NativeA630GxRail){};
    hfi_state = (struct NativeA630Hfi){};
    smmu_state = (struct NativeA630Smmu){};
    state = (struct NativeA630BringupState){};
    reset_hardware();
    smmu_config = make_smmu_config(&fixture);
    fixture.gmu_boot = &gmu_boot;
    fixture.gx = &gx_state;
    fixture.hfi = &hfi_state;
    fixture.answer_init = true;
    fixture.answer_hfi = true;
    fixture.gx_start_ack = true;
    fixture.gx_sptprac_on = true;
    fixture.hfi_drop_at = 2u;
    lifecycle.hfi_config.poll_budget = 8u;
    config = make_config(&lifecycle, &images, &fixture);
    CHECK(NativeA630BringupStart(&state, &config) == NativeA630HfiTimeout);
    CHECK(state.failed && state.quiesced && !state.ready);
    CHECK(hfi_state.poisoned && hfi_state.stage == NativeA630HfiStageVersion);
    CHECK(fixture.hfi_commands == 2u && fixture.hfi_fatal == 0u);
    CHECK(!gmu_boot.running && !gmu_boot.memory_prepared);
    CHECK(!gx_state.active && !gx_state.registers_changed &&
        gx_state.phase == NativeA630GxPhaseOff);
    CHECK(fixture.gx_stop_saw_gmu_running);
    CHECK(fixture.releases == 1 && !board.reserved && board.quiesced);
    CHECK(fixture.smmu_acquires == 0 && !smmu_state.attempted &&
        !smmu_state.prepared);
    CHECK(*word(gmu_window, GmuResetOffset) == 1u);

    fixture = (struct Fixture){};
    board = (struct NativeA630Board){};
    gmu_state = (struct NativeA630Gmu){};
    gmu_boot = (struct NativeA630GmuBoot){};
    gx_state = (struct NativeA630GxRail){};
    hfi_state = (struct NativeA630Hfi){};
    smmu_state = (struct NativeA630Smmu){};
    state = (struct NativeA630BringupState){};
    reset_hardware();
    smmu_config = make_smmu_config(&fixture);
    fixture.gmu_boot = &gmu_boot;
    fixture.gx = &gx_state;
    fixture.hfi = &hfi_state;
    fixture.answer_init = true;
    fixture.answer_hfi = true;
    fixture.gx_start_ack = false;
    fixture.gx_sptprac_on = true;
    config = make_config(&lifecycle, &images, &fixture);
    CHECK(NativeA630BringupStart(&state, &config) == NativeA630GxOob);
    CHECK(state.failed && state.quiesced && !state.ready);
    CHECK(!gmu_boot.running && !gmu_boot.memory_prepared &&
        !gmu_boot.hfi_started);
    CHECK(!gx_state.active && !gx_state.registers_changed &&
        gx_state.phase == NativeA630GxPhaseOff);
    CHECK(fixture.releases == 1 && !board.reserved && board.quiesced);
    CHECK(fixture.smmu_acquires == 0 && !smmu_state.attempted);
    CHECK(*word(gmu_window, GmuResetOffset) == 1u);

    fixture = (struct Fixture){};
    board = (struct NativeA630Board){};
    gmu_state = (struct NativeA630Gmu){};
    gmu_boot = (struct NativeA630GmuBoot){};
    gx_state = (struct NativeA630GxRail){};
    hfi_state = (struct NativeA630Hfi){};
    smmu_state = (struct NativeA630Smmu){};
    state = (struct NativeA630BringupState){};
    reset_hardware();
    smmu_config = make_smmu_config(&fixture);
    fixture.gmu_boot = &gmu_boot;
    fixture.gx = &gx_state;
    fixture.hfi = &hfi_state;
    fixture.answer_init = true;
    fixture.answer_hfi = false;
    fixture.gx_start_ack = true;
    fixture.gx_sptprac_on = true;
    config = make_config(&lifecycle, &images, &fixture);
    CHECK(NativeA630BringupStart(&state, &config) == NativeA630GmuBootHfi);
    CHECK(state.failed && state.quiesced && !state.ready);
    CHECK(!gmu_boot.running && !gmu_boot.memory_prepared &&
        !gmu_boot.hfi_started);
    CHECK(!gx_state.active && !gx_state.registers_changed &&
        gx_state.phase == NativeA630GxPhaseOff);
    CHECK(fixture.gx_stop_saw_gmu_running);
    CHECK(fixture.releases == 1 && !board.reserved && board.quiesced);
    CHECK(fixture.smmu_acquires == 0 && !smmu_state.attempted);
    CHECK(*word(gmu_window, GmuResetOffset) == 1u);

    puts("PASS: A630 lifecycle orders GX, GMU, HFI and SMMU with cleanup");
    return 0;
}
