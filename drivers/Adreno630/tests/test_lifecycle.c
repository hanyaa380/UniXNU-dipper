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
    RsccBusyOffset = 0x23000u + 0x101u * 4u,
    PdcEnableOffset = 0x1140u * 4u,
    CbcrEnable = 1u << 0,
    CbcrOff = 1u << 31,
    GdscPowerOn = 1u << 31,
    GdscrSwCollapse = 1u << 0,
    RcgCmdUpdate = 1u << 0,
    RcgCmdRootOff = 1u << 31,
    StepBoot = 1,
    StepSmmu,
    StepStartCp,
    StepRender,
    StepPublish,
    StepStopCp,
    StepCount = 12
};

alignas(4) static uint8_t gcc_window[0x1f0000];
alignas(4) static uint8_t gpu[0x40000];
alignas(4) static uint8_t gpucc[0x9000];
alignas(4) static uint8_t gmu_window[0x30000];
alignas(4) static uint8_t smmu[0x10000];
alignas(4) static uint8_t pdc[0x10000];
alignas(4) static uint8_t sequence[0x10000];
alignas(4) static uint8_t gmu_firmware[NativeA630GmuFirmwareBytes];
alignas(4) static uint8_t sqe_firmware[NativeA630SqeFirmwareBytes];
alignas(4) static uint8_t zap_mdt_firmware[NativeA630ZapMdtBytes];
alignas(4) static uint8_t zap_b02_firmware[NativeA630ZapB02Bytes];
alignas(4) static uint8_t dma_block[0x10000];
static struct NativeA630Gmu gmu_state;

struct Fixture {
    int steps[StepCount];
    size_t count;
    int fail_step;
    struct NativeA630GmuBoot *gmu_boot;
    bool answer_init;
    bool answer_hfi;
    size_t releases;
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
    (void)cookie;
    (void)base;
    (void)bytes;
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
program_smmu(void *cookie)
{
    return record((struct Fixture *)cookie, StepSmmu);
}

static int
start_cp(void *cookie) { return record((struct Fixture *)cookie, StepStartCp); }
static int
render(void *cookie) { return record((struct Fixture *)cookie, StepRender); }
static int
publish(void *cookie) { return record((struct Fixture *)cookie, StepPublish); }
static int
stop_cp(void *cookie) { return record((struct Fixture *)cookie, StepStopCp); }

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
    *word(pdc, PdcEnableOffset) = 1u;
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

int
main(void)
{
    struct Fixture fixture = {};
    struct NativeA630Board board = {};
    struct NativeA630GmuBoot gmu_boot = {};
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
    lifecycle = (struct NativeA630Lifecycle){
        .board = &board,
        .gmu = &gmu_state,
        .gmu_boot = &gmu_boot,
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
        .wait_us = fake_wait,
        .smmu_cookie = &fixture,
        .program_smmu = program_smmu
    };
    fixture.gmu_boot = &gmu_boot;
    fixture.answer_init = true;
    fixture.answer_hfi = true;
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
    CHECK(fixture.count == 5);
    CHECK(fixture.steps[0] == StepBoot && fixture.steps[1] == StepSmmu &&
        fixture.steps[2] == StepStartCp && fixture.steps[3] == StepRender &&
        fixture.steps[4] == StepPublish);
    CHECK(NativeA630BringupStop(&state, &config) == 0);
    CHECK(!board.reserved && board.quiesced && !state.ready);
    CHECK(!gmu_boot.running && !gmu_boot.memory_prepared &&
        fixture.releases == 1);
    CHECK(fixture.steps[5] == StepStopCp);

    fixture = (struct Fixture){};
    board = (struct NativeA630Board){};
    gmu_state = (struct NativeA630Gmu){};
    gmu_boot = (struct NativeA630GmuBoot){};
    state = (struct NativeA630BringupState){};
    reset_hardware();
    *word(gmu_window, GmuResetOffset) = 0;
    fixture.gmu_boot = &gmu_boot;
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
    state = (struct NativeA630BringupState){};
    reset_hardware();
    fixture.gmu_boot = &gmu_boot;
    fixture.answer_init = true;
    fixture.answer_hfi = true;
    fixture.fail_step = StepSmmu;
    config = make_config(&lifecycle, &images, &fixture);
    CHECK(NativeA630BringupStart(&state, &config) == -(int)StepSmmu);
    CHECK(state.failed && state.quiesced && !state.ready);
    CHECK(!gmu_boot.running && !gmu_boot.memory_prepared);
    CHECK(fixture.releases == 1 && !board.reserved && board.quiesced);
    CHECK(*word(gmu_window, GmuResetOffset) == 1u);

    puts("PASS: A630 lifecycle cold-starts GMU and stops it before board quiesce");
    return 0;
}
