/* SPDX-License-Identifier: MIT */
#include "NativeA630Bringup.h"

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
    StepReserve = 1,
    StepQualifyGmu,
    StepBootGmu,
    StepSmmu,
    StepStartCp,
    StepRender,
    StepPublish,
    StepStopCp,
    StepQuiesce,
    StepCount = 16
};

struct Fixture {
    int steps[StepCount];
    size_t count;
    int fail_step;
    int stop_status;
    int quiesce_status;
};

static int
record(struct Fixture *fixture, int step)
{
    if (fixture->count < StepCount) {
        fixture->steps[fixture->count++] = step;
    }
    return step == fixture->fail_step ? -step : 0;
}

static int reserve(void *cookie) { return record((struct Fixture *)cookie, StepReserve); }
static int qualify_gmu(void *cookie) { return record((struct Fixture *)cookie, StepQualifyGmu); }
static int boot_gmu(void *cookie) { return record((struct Fixture *)cookie, StepBootGmu); }
static int program_smmu(void *cookie) { return record((struct Fixture *)cookie, StepSmmu); }
static int quiesce(void *cookie) { return record((struct Fixture *)cookie, StepQuiesce); }
static int start_cp(void *cookie) { return record((struct Fixture *)cookie, StepStartCp); }
static int render(void *cookie) { return record((struct Fixture *)cookie, StepRender); }
static int publish(void *cookie) { return record((struct Fixture *)cookie, StepPublish); }
static int stop_cp(void *cookie)
{
    struct Fixture *fixture = (struct Fixture *)cookie;

    (void)record(fixture, StepStopCp);
    return fixture->stop_status;
}

static struct NativeA630BringupConfig
config_for(struct Fixture *fixture, const struct NativeA630Profile *profile,
    const struct NativeA630FirmwareImages *firmware)
{
    const struct NativeA630BringupConfig config = {
        .profile = profile,
        .board = {
            .cookie = fixture,
            .reserve = reserve,
            .qualify_gmu = qualify_gmu,
            .boot_gmu = boot_gmu,
            .program_smmu = program_smmu,
            .quiesce = quiesce
        },
        .core = {
            .cookie = fixture,
            .start_command_processor = start_cp,
            .render_known_image = render,
            .publish_user_client = publish,
            .stop_command_processor = stop_cp
        },
        .firmware = *firmware
    };

    return config;
}

static void
fill_firmware(struct NativeA630FirmwareImages *images, uint8_t *gmu,
    uint8_t *sqe, uint8_t *mdt, uint8_t *b02)
{
    static const uint8_t gmu_tail[] = { 211, 97, 102, 10 };
    static const uint8_t sqe_tail[] = { 230, 191, 25, 70 };
    static const uint8_t mdt_tail[] = { 250, 218, 12, 109 };
    static const uint8_t b02_tail[] = { 150, 142, 132, 150 };

    memset(gmu, 0, NativeA630GmuFirmwareBytes);
    memset(sqe, 0, NativeA630SqeFirmwareBytes);
    memset(mdt, 0, NativeA630ZapMdtBytes);
    memset(b02, 0, NativeA630ZapB02Bytes);
    memcpy(gmu + NativeA630GmuFirmwareBytes - sizeof(gmu_tail), gmu_tail,
        sizeof(gmu_tail));
    memcpy(sqe + NativeA630SqeFirmwareBytes - sizeof(sqe_tail), sqe_tail,
        sizeof(sqe_tail));
    memcpy(mdt + NativeA630ZapMdtBytes - sizeof(mdt_tail), mdt_tail,
        sizeof(mdt_tail));
    memcpy(b02 + NativeA630ZapB02Bytes - sizeof(b02_tail), b02_tail,
        sizeof(b02_tail));
    images->gmu = gmu;
    images->gmu_bytes = NativeA630GmuFirmwareBytes;
    images->sqe = sqe;
    images->sqe_bytes = NativeA630SqeFirmwareBytes;
    images->zap_mdt = mdt;
    images->zap_mdt_bytes = NativeA630ZapMdtBytes;
    images->zap_b02 = b02;
    images->zap_b02_bytes = NativeA630ZapB02Bytes;
}

int
main(void)
{
    uint8_t gmu[NativeA630GmuFirmwareBytes];
    uint8_t sqe[NativeA630SqeFirmwareBytes];
    uint8_t mdt[NativeA630ZapMdtBytes];
    uint8_t b02[NativeA630ZapB02Bytes];
    struct NativeA630FirmwareImages images = {};
    const struct NativeA630Profile *profile = &NativeA630DefaultProfile;
    struct Fixture fixture = {};
    struct NativeA630BringupState state = {};
    struct NativeA630BringupConfig config;
    const int expected[] = { StepReserve, StepQualifyGmu, StepBootGmu, StepSmmu,
        StepStartCp, StepRender, StepPublish };

    fill_firmware(&images, gmu, sqe, mdt, b02);
    CHECK(NativeA630FirmwareMatches(
        &profile->firmware[NativeA630FirmwareGmu], gmu,
        NativeA630GmuFirmwareBytes));
    CHECK(NativeA630FirmwareMatches(
        &profile->firmware[NativeA630FirmwareSqe], sqe,
        NativeA630SqeFirmwareBytes));
    CHECK(NativeA630FirmwareMatches(
        &profile->firmware[NativeA630FirmwareZapMdt], mdt,
        NativeA630ZapMdtBytes));
    CHECK(NativeA630FirmwareMatches(
        &profile->firmware[NativeA630FirmwareZapB02], b02,
        NativeA630ZapB02Bytes));
    config = config_for(&fixture, profile, &images);

    CHECK(NativeA630BringupStart(&state, &config) == 0);
    CHECK(state.ready && state.phase == NativeA630PhaseReady);
    CHECK(fixture.count == sizeof(expected) / sizeof(expected[0]));
    CHECK(!memcmp(fixture.steps, expected, sizeof(expected)));
    CHECK(NativeA630BringupStart(&state, &config) == -2);
    CHECK(NativeA630BringupStop(&state, &config) == 0);
    CHECK(state.phase == NativeA630PhaseSmmu && state.quiesced && !state.ready);
    CHECK(fixture.steps[fixture.count - 2] == StepStopCp);
    CHECK(fixture.steps[fixture.count - 1] == StepQuiesce);

    for (int failing = StepReserve; failing <= StepPublish; failing++) {
        memset(&fixture, 0, sizeof(fixture));
        memset(&state, 0, sizeof(state));
        fixture.fail_step = failing;
        config = config_for(&fixture, profile, &images);
        CHECK(NativeA630BringupStart(&state, &config) != 0);
        CHECK(state.failed && !state.ready);
        if (failing == StepReserve) {
            CHECK(fixture.count == 1);
        } else {
            CHECK(fixture.steps[fixture.count - 1] == StepQuiesce);
        }
        if (failing >= StepRender && failing <= StepPublish) {
            bool stopped = false;
            for (size_t index = 0; index < fixture.count; index++) {
                stopped |= fixture.steps[index] == StepStopCp;
            }
            CHECK(stopped);
        }
    }

    {
        struct NativeA630FirmwareImages bad = images;
        uint8_t corrupt = gmu[0];

        gmu[0] ^= 0xffu;
        memset(&fixture, 0, sizeof(fixture));
        memset(&state, 0, sizeof(state));
        config = config_for(&fixture, profile, &bad);
        CHECK(NativeA630BringupStart(&state, &config) == -3);
        CHECK(fixture.count == 0 && state.failed);
        gmu[0] = corrupt;
    }

    {
        struct NativeA630Profile bad = *profile;

        bad.chip_id = 0;
        memset(&fixture, 0, sizeof(fixture));
        memset(&state, 0, sizeof(state));
        config = config_for(&fixture, &bad, &images);
        CHECK(NativeA630BringupStart(&state, &config) == -3);
        CHECK(fixture.count == 0 && state.failed);
    }

    puts("PASS: A630 official bring-up ordering and failure cleanup");
    return 0;
}
