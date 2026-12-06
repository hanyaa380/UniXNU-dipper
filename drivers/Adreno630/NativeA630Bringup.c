/* SPDX-License-Identifier: MIT */
#include "NativeA630Bringup.h"

static bool
native_a630_valid_board(const struct NativeA630BoardOps *ops)
{
    return ops->reserve != NULL && ops->qualify_gmu != NULL &&
        ops->boot_gmu != NULL &&
        ops->program_smmu != NULL && ops->quiesce != NULL;
}

static bool
native_a630_valid_core(const struct NativeA630CoreOps *ops)
{
    return ops->start_command_processor != NULL &&
        ops->render_known_image != NULL && ops->publish_user_client != NULL &&
        ops->stop_command_processor != NULL;
}

static bool
native_a630_valid_firmware(const struct NativeA630FirmwareImages *images,
    const struct NativeA630Profile *profile)
{
    return NativeA630FirmwareMatches(
            &profile->firmware[NativeA630FirmwareGmu], images->gmu,
            images->gmu_bytes) &&
        NativeA630FirmwareMatches(
            &profile->firmware[NativeA630FirmwareSqe], images->sqe,
            images->sqe_bytes) &&
        NativeA630FirmwareMatches(
            &profile->firmware[NativeA630FirmwareZapMdt], images->zap_mdt,
            images->zap_mdt_bytes) &&
        NativeA630FirmwareMatches(
            &profile->firmware[NativeA630FirmwareZapB02], images->zap_b02,
            images->zap_b02_bytes);
}

static int
native_a630_fail(struct NativeA630BringupState *state,
    const struct NativeA630BringupConfig *config, int status)
{
    state->failed = true;
    state->ready = false;
    state->last_status = status;
    if (state->command_processor_started) {
        (void)config->core.stop_command_processor(config->core.cookie);
        state->command_processor_started = false;
    }
    if (state->phase >= NativeA630PhaseReserved && !state->quiesced) {
        state->quiesced = config->board.quiesce(config->board.cookie) == 0;
    }
    return status;
}

int
NativeA630BringupStart(struct NativeA630BringupState *state,
    const struct NativeA630BringupConfig *config)
{
    int status;

    if (state == NULL || config == NULL || config->profile == NULL ||
        !native_a630_valid_board(&config->board) ||
        !native_a630_valid_core(&config->core)) {
        return -1;
    }
    if (state->started) {
        return -2;
    }
    state->started = true;
    if (NativeA630ValidateProfile(config->profile) != NativeA630ProfileOk ||
        !native_a630_valid_firmware(&config->firmware, config->profile)) {
        state->failed = true;
        state->last_status = -3;
        return -3;
    }

    if ((status = config->board.reserve(config->board.cookie)) != 0) {
        state->failed = true;
        state->last_status = status;
        return status;
    }
    state->phase = NativeA630PhaseReserved;
    if ((status = config->board.qualify_gmu(config->board.cookie)) != 0) {
        return native_a630_fail(state, config, status);
    }
    state->phase = NativeA630PhaseGmuQualification;
    if ((status = config->board.boot_gmu(config->board.cookie)) != 0) {
        return native_a630_fail(state, config, status);
    }
    state->phase = NativeA630PhaseGmu;
    if ((status = config->board.program_smmu(config->board.cookie)) != 0) {
        return native_a630_fail(state, config, status);
    }
    state->phase = NativeA630PhaseSmmu;
    if ((status = config->core.start_command_processor(config->core.cookie)) != 0) {
        return native_a630_fail(state, config, status);
    }
    state->command_processor_started = true;
    state->phase = NativeA630PhaseCommandProcessor;
    if ((status = config->core.render_known_image(config->core.cookie)) != 0) {
        return native_a630_fail(state, config, status);
    }
    state->phase = NativeA630PhaseRender;
    if ((status = config->core.publish_user_client(config->core.cookie)) != 0) {
        return native_a630_fail(state, config, status);
    }
    state->phase = NativeA630PhaseReady;
    state->ready = true;
    state->last_status = 0;
    return 0;
}

int
NativeA630BringupStop(struct NativeA630BringupState *state,
    const struct NativeA630BringupConfig *config)
{
    int stop_status;
    int quiesce_status;

    if (state == NULL || config == NULL || !state->ready ||
        state->failed || !state->started) {
        return -1;
    }
    stop_status = config->core.stop_command_processor(config->core.cookie);
    state->command_processor_started = false;
    state->ready = false;
    state->phase = NativeA630PhaseSmmu;
    quiesce_status = config->board.quiesce(config->board.cookie);
    state->quiesced = quiesce_status == 0;
    if (stop_status != 0 || quiesce_status != 0) {
        state->failed = true;
        state->last_status = stop_status != 0 ? stop_status : quiesce_status;
        return state->last_status;
    }
    state->last_status = 0;
    return 0;
}
