/* SPDX-License-Identifier: MIT */
#include "NativeA630GxRail.h"

#include <string.h>

enum {
    GpuccGxGdscr = 0x100cu,
    GmuGxGdscrAliasWord = 0x9c03u,
    GmuBootSlumberOptionWord = 0x23f8u,
    GmuGxVoteIndexWord = 0x23f9u,
    GmuMxVoteIndexWord = 0x23fau,
    GmuSptpracControlWord = 0x0081u,
    GmuSptpracStatusWord = 0x50d0u,
    GmuRpmhPowerStateWord = 0x50ecu,
    G2hInterruptClrWord = 0x5191u,
    G2hInterruptInfoWord = 0x5192u,
    H2gInterruptSetWord = 0x5194u,
    BootSlumberSetBit = 22u,
    BootSlumberAckBit = 30u,
    GdscPowerOn = 1u << 31,
    GdscrSwCollapse = 1u << 0,
    GdscrRetention = 1u << 11,
    SptpracPowerOff = 0x04u,
    SptpracOnMask = 0x38u,
    SptpracOnValue = 0x28u,
    SptpracEnableValue = 0x778000u,
    SptpracDisableValue = 0x778001u,
    RpmhPowerOffValue = 0x0fu
};

static uint32_t
native_a630_gx_word_offset(uint32_t word)
{
    return word * 4u;
}

static enum NativeA630GxResult
native_a630_gx_read(const struct NativeA630GxRail *rail,
    enum NativeA630WindowKind window, uint32_t offset, uint32_t *value)
{
    return NativeA630IoRead32(rail->config.io, window, offset, value) == 0 ?
        NativeA630GxOk : NativeA630GxIo;
}

static enum NativeA630GxResult
native_a630_gx_write(struct NativeA630GxRail *rail,
    enum NativeA630WindowKind window, uint32_t offset, uint32_t value)
{
    return NativeA630IoWrite32(rail->config.io, window, offset, value) == 0 ?
        NativeA630GxOk : NativeA630GxIo;
}

static enum NativeA630GxResult
native_a630_gx_barrier(struct NativeA630GxRail *rail)
{
    return NativeA630IoBarrier(rail->config.io) == 0 ? NativeA630GxOk :
        NativeA630GxIo;
}

static enum NativeA630GxResult
native_a630_gx_wait(struct NativeA630GxRail *rail, uint32_t microseconds)
{
    return rail->config.wait_us(rail->config.wait_cookie, microseconds) == 0 ?
        NativeA630GxOk : NativeA630GxWait;
}

static enum NativeA630GxResult
native_a630_gx_write_checked(struct NativeA630GxRail *rail, uint32_t word,
    uint32_t value)
{
    uint32_t offset = native_a630_gx_word_offset(word);
    uint32_t got;
    enum NativeA630GxResult result;

    if ((result = native_a630_gx_write(rail, NativeA630WindowGmu, offset,
        value)) != NativeA630GxOk ||
        (result = native_a630_gx_barrier(rail)) != NativeA630GxOk ||
        (result = native_a630_gx_read(rail, NativeA630WindowGmu, offset,
        &got)) != NativeA630GxOk) {
        return result;
    }
    return got == value ? NativeA630GxOk : NativeA630GxReadback;
}

static enum NativeA630GxResult
native_a630_gx_oob_request(struct NativeA630GxRail *rail)
{
    enum NativeA630GxResult result;

    rail->phase = NativeA630GxPhaseOob;
    rail->oob_info = 0u;
    if ((result = native_a630_gx_write(rail, NativeA630WindowGmu,
        native_a630_gx_word_offset(H2gInterruptSetWord),
        1u << BootSlumberSetBit)) != NativeA630GxOk ||
        (result = native_a630_gx_barrier(rail)) != NativeA630GxOk) {
        return result;
    }
    for (unsigned poll = 0; poll < rail->config.poll_budget; poll++) {
        if ((result = native_a630_gx_read(rail, NativeA630WindowGmu,
            native_a630_gx_word_offset(G2hInterruptInfoWord),
            &rail->oob_info)) != NativeA630GxOk) {
            return result;
        }
        if ((rail->oob_info & (1u << BootSlumberAckBit)) != 0u) {
            if ((result = native_a630_gx_write(rail, NativeA630WindowGmu,
                native_a630_gx_word_offset(G2hInterruptClrWord),
                1u << BootSlumberAckBit)) != NativeA630GxOk ||
                (result = native_a630_gx_barrier(rail)) !=
                NativeA630GxOk) {
                return result;
            }
            return NativeA630GxOk;
        }
        if ((result = native_a630_gx_wait(rail,
            NativeA630GxOobPollMicroseconds)) != NativeA630GxOk) {
            return result;
        }
    }
    return NativeA630GxOob;
}

static enum NativeA630GxResult
native_a630_gx_restore(struct NativeA630GxRail *rail)
{
    enum NativeA630GxResult result;
    enum NativeA630GxResult first = NativeA630GxOk;

    if (!rail->registers_changed) {
        return NativeA630GxOk;
    }
    rail->phase = NativeA630GxPhaseRestore;
    if ((result = native_a630_gx_write_checked(rail,
        GmuBootSlumberOptionWord, rail->old_boot_slumber_option)) !=
        NativeA630GxOk) {
        first = result;
    }
    if ((result = native_a630_gx_write_checked(rail, GmuGxVoteIndexWord,
        rail->old_gx_vote)) != NativeA630GxOk && first == NativeA630GxOk) {
        first = result;
    }
    if ((result = native_a630_gx_write_checked(rail, GmuMxVoteIndexWord,
        rail->old_mx_vote)) != NativeA630GxOk && first == NativeA630GxOk) {
        first = result;
    }
    if ((result = native_a630_gx_write_checked(rail, GmuSptpracControlWord,
        rail->old_sptprac_control)) != NativeA630GxOk &&
        first == NativeA630GxOk) {
        first = result;
    }
    if (first == NativeA630GxOk) {
        rail->registers_changed = false;
    }
    return first == NativeA630GxOk ? NativeA630GxOk : NativeA630GxRestore;
}

static enum NativeA630GxResult
native_a630_gx_power_off(struct NativeA630GxRail *rail)
{
    enum NativeA630GxResult oob;
    enum NativeA630GxResult result;
    uint32_t alias;
    bool sptprac_off = false;

    if (!rail->active) {
        return NativeA630GxOk;
    }
    rail->phase = NativeA630GxPhaseSlumber;
    if ((result = native_a630_gx_read(rail, NativeA630WindowGmu,
        native_a630_gx_word_offset(GmuGxGdscrAliasWord), &alias)) !=
        NativeA630GxOk ||
        (result = native_a630_gx_write(rail, NativeA630WindowGmu,
        native_a630_gx_word_offset(GmuGxGdscrAliasWord),
        alias | GdscrRetention)) != NativeA630GxOk ||
        (result = native_a630_gx_barrier(rail)) != NativeA630GxOk ||
        (result = native_a630_gx_write_checked(rail, GmuSptpracControlWord,
        SptpracDisableValue)) != NativeA630GxOk) {
        return result;
    }
    for (unsigned poll = 0; poll < rail->config.poll_budget; poll++) {
        if ((result = native_a630_gx_read(rail, NativeA630WindowGmu,
            native_a630_gx_word_offset(GmuSptpracStatusWord),
            &rail->sptprac_status)) != NativeA630GxOk) {
            return result;
        }
        if ((rail->sptprac_status & SptpracPowerOff) != 0u) {
            sptprac_off = true;
            break;
        }
        if ((result = native_a630_gx_wait(rail,
            NativeA630GxSptpracPollMicroseconds)) != NativeA630GxOk) {
            return result;
        }
    }
    if (!sptprac_off) {
        return NativeA630GxSptprac;
    }
    if ((result = native_a630_gx_write_checked(rail,
        GmuBootSlumberOptionWord, 1u)) != NativeA630GxOk) {
        return result;
    }
    oob = native_a630_gx_oob_request(rail);
    if (oob == NativeA630GxWait || oob == NativeA630GxIo) {
        return oob;
    }
    if ((result = native_a630_gx_wait(rail,
        NativeA630GxPowerSettleMicroseconds)) != NativeA630GxOk) {
        return result;
    }
    if ((result = native_a630_gx_read(rail, NativeA630WindowGmu,
        native_a630_gx_word_offset(GmuRpmhPowerStateWord),
        &rail->rpmh_power_state)) != NativeA630GxOk ||
        (result = native_a630_gx_read(rail, NativeA630WindowGpucc,
        GpuccGxGdscr, &rail->gx_gdscr)) != NativeA630GxOk) {
        return result;
    }
    if (rail->rpmh_power_state != RpmhPowerOffValue ||
        (rail->gx_gdscr & (GdscPowerOn | GdscrSwCollapse)) !=
        GdscrSwCollapse) {
        return NativeA630GxSlumber;
    }
    rail->active = false;
    rail->phase = NativeA630GxPhaseOff;
    return NativeA630GxOk;
}

static enum NativeA630GxResult
native_a630_gx_rollback(struct NativeA630GxRail *rail,
    enum NativeA630GxResult failure)
{
    enum NativeA630GxResult result = NativeA630GxOk;

    if (rail->active) {
        result = native_a630_gx_power_off(rail);
    }
    if (result == NativeA630GxOk) {
        result = native_a630_gx_restore(rail);
    }
    if (result == NativeA630GxOk) {
        rail->phase = NativeA630GxPhaseOff;
    }
    return result == NativeA630GxOk ? failure : result;
}

enum NativeA630GxResult
NativeA630GxRailStart(struct NativeA630GxRail *rail,
    const struct NativeA630GxRailConfig *config)
{
    enum NativeA630GxResult result;
    uint32_t value;

    if (rail == NULL || config == NULL) {
        return NativeA630GxNull;
    }
    if (rail->attempted || rail->active) {
        return NativeA630GxState;
    }
    memset(rail, 0, sizeof(*rail));
    rail->config = *config;
    if (rail->config.poll_budget == 0u) {
        rail->config.poll_budget = NativeA630GxDefaultPollBudget;
    }
    rail->phase = NativeA630GxPhaseValidate;
    if (config->profile == NULL || config->io == NULL || config->boot == NULL ||
        config->wait_us == NULL ||
        NativeA630ValidateProfile(config->profile) != NativeA630ProfileOk) {
        rail->result = config->profile == NULL || config->io == NULL ||
            config->boot == NULL || config->wait_us == NULL ?
            NativeA630GxNull : NativeA630GxProfile;
        return rail->result;
    }
    if (!config->boot->running ||
        config->boot->result != NativeA630GmuBootOk ||
        config->boot->phase != NativeA630GmuBootPhaseGx ||
        config->boot->hfi_started) {
        rail->result = NativeA630GxState;
        return rail->result;
    }
    if ((result = native_a630_gx_read(rail, NativeA630WindowGpucc,
        GpuccGxGdscr, &rail->gx_gdscr)) != NativeA630GxOk) {
        rail->result = result;
        return rail->result;
    }
    if ((rail->gx_gdscr & (GdscPowerOn | GdscrSwCollapse)) !=
        GdscrSwCollapse) {
        rail->result = NativeA630GxState;
        return rail->result;
    }

    rail->phase = NativeA630GxPhaseRegisters;
    if ((result = native_a630_gx_read(rail, NativeA630WindowGmu,
        native_a630_gx_word_offset(GmuBootSlumberOptionWord),
        &rail->old_boot_slumber_option)) != NativeA630GxOk ||
        (result = native_a630_gx_read(rail, NativeA630WindowGmu,
        native_a630_gx_word_offset(GmuGxVoteIndexWord),
        &rail->old_gx_vote)) != NativeA630GxOk ||
        (result = native_a630_gx_read(rail, NativeA630WindowGmu,
        native_a630_gx_word_offset(GmuMxVoteIndexWord),
        &rail->old_mx_vote)) != NativeA630GxOk ||
        (result = native_a630_gx_read(rail, NativeA630WindowGmu,
        native_a630_gx_word_offset(GmuSptpracControlWord),
        &rail->old_sptprac_control)) != NativeA630GxOk) {
        rail->result = result;
        return rail->result;
    }
    rail->attempted = true;
    rail->registers_changed = true;
    if ((result = native_a630_gx_write_checked(rail,
        GmuBootSlumberOptionWord, 0u)) != NativeA630GxOk ||
        (result = native_a630_gx_write_checked(rail, GmuGxVoteIndexWord,
        config->profile->gx_vote_index)) != NativeA630GxOk ||
        (result = native_a630_gx_write_checked(rail, GmuMxVoteIndexWord,
        config->profile->mx_vote_index)) != NativeA630GxOk) {
        rail->result = native_a630_gx_rollback(rail, result);
        return rail->result;
    }
    result = native_a630_gx_oob_request(rail);
    if (result != NativeA630GxOk) {
        rail->result = native_a630_gx_rollback(rail, result);
        return rail->result;
    }
    rail->active = true;
    if ((result = native_a630_gx_wait(rail,
        NativeA630GxPowerSettleMicroseconds)) != NativeA630GxOk ||
        (result = native_a630_gx_read(rail, NativeA630WindowGmu,
        native_a630_gx_word_offset(GmuGxGdscrAliasWord),
        &rail->gx_alias)) != NativeA630GxOk ||
        (result = native_a630_gx_read(rail, NativeA630WindowGpucc,
        GpuccGxGdscr, &rail->gx_gdscr)) != NativeA630GxOk) {
        rail->result = native_a630_gx_rollback(rail, result);
        return rail->result;
    }
    rail->phase = NativeA630GxPhaseGxPower;
    if ((rail->gx_alias & GdscPowerOn) == 0u ||
        (rail->gx_alias & GdscrSwCollapse) != 0u) {
        rail->result = native_a630_gx_rollback(rail, NativeA630GxGxPower);
        return rail->result;
    }

    rail->phase = NativeA630GxPhaseSptprac;
    if ((result = native_a630_gx_write_checked(rail, GmuSptpracControlWord,
        SptpracEnableValue)) != NativeA630GxOk) {
        rail->result = native_a630_gx_rollback(rail, result);
        return rail->result;
    }
    for (unsigned poll = 0; poll < rail->config.poll_budget; poll++) {
        if ((result = native_a630_gx_read(rail, NativeA630WindowGmu,
            native_a630_gx_word_offset(GmuSptpracStatusWord), &value)) !=
            NativeA630GxOk) {
            rail->result = native_a630_gx_rollback(rail, result);
            return rail->result;
        }
        rail->sptprac_status = value;
        if ((value & SptpracOnMask) == SptpracOnValue) {
            rail->phase = NativeA630GxPhaseOn;
            rail->result = NativeA630GxOk;
            return rail->result;
        }
        if ((result = native_a630_gx_wait(rail,
            NativeA630GxSptpracPollMicroseconds)) != NativeA630GxOk) {
            rail->result = native_a630_gx_rollback(rail, result);
            return rail->result;
        }
    }
    rail->result = native_a630_gx_rollback(rail, NativeA630GxSptprac);
    return rail->result;
}

enum NativeA630GxResult
NativeA630GxRailStop(struct NativeA630GxRail *rail)
{
    enum NativeA630GxResult result;

    if (rail == NULL || rail->config.io == NULL) {
        return NativeA630GxNull;
    }
    if (!rail->attempted) {
        return NativeA630GxState;
    }
    if (!rail->active) {
        rail->result = native_a630_gx_restore(rail);
        if (rail->result == NativeA630GxOk) {
            rail->phase = NativeA630GxPhaseOff;
        }
        return rail->result;
    }
    if (!rail->config.boot->running ||
        rail->config.boot->result != NativeA630GmuBootOk) {
        return NativeA630GxState;
    }
    result = native_a630_gx_power_off(rail);
    if (result != NativeA630GxOk) {
        rail->result = result;
        return rail->result;
    }
    rail->result = native_a630_gx_restore(rail);
    if (rail->result == NativeA630GxOk) {
        rail->phase = NativeA630GxPhaseOff;
    }
    return rail->result;
}
