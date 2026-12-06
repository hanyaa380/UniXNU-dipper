/* SPDX-License-Identifier: MIT */
#include "NativeA630Gmu.h"

#include <string.h>

enum {
    GpuccGxGdscr = 0x100cu,
    GdscPowerOn = 1u << 31,
    GdscrSwCollapse = 1u << 0,
    GmuRpmhCtrlWord = 0x50e8u
};

struct NativeA630GmuBootRegister {
    uint32_t word;
    uint32_t value;
};

static const struct NativeA630GmuBootRegister
    native_a630_gmu_boot_registers[NativeA630GmuBootRegisterCount] = {
    { 0x51ccu, 1u },
    { 0x501cu, 0u },
    { 0x5001u, 2u },
    { 0x5185u, 0x60009000u },
    { 0x5184u, 1u },
    { 0x9311u, 0x802800a0u },
    { 0x502du, 0x4052u },
    { 0x5182u, 0x6030100u },
    { 0x5100u, 0x60005003u },
    { 0x4c0fu, 1u },
    { 0x4c00u, 1u },
    { 0x4c01u, 1u },
    { 0x50c0u, 0x09c40400u },
    { GmuRpmhCtrlWord, 0xf11u },
    { 0x5101u, 0u }
};

static uint32_t
native_a630_word_offset(uint32_t word)
{
    return word * 4u;
}

static uint32_t
native_a630_firmware_word(const uint8_t *firmware, uint32_t index)
{
    const uint8_t *at = firmware + index * 4u;

    return (uint32_t)at[0] | (uint32_t)at[1] << 8 |
        (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}

static enum NativeA630GmuResult
native_a630_gmu_read(struct NativeA630Gmu *gmu, const struct NativeA630Io *io,
    enum NativeA630WindowKind window, uint32_t offset, uint32_t *value)
{
    (void)gmu;
    return NativeA630IoRead32(io, window, offset, value) == 0 ?
        NativeA630GmuOk : NativeA630GmuIo;
}

static enum NativeA630GmuResult
native_a630_gmu_write(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, uint32_t offset, uint32_t value)
{
    return NativeA630IoWrite32(io, window, offset, value) == 0 ?
        NativeA630GmuOk : NativeA630GmuIo;
}

static enum NativeA630GmuResult
native_a630_gmu_restore(struct NativeA630Gmu *gmu, const struct NativeA630Io *io)
{
    enum NativeA630GmuResult result;
    enum NativeA630GmuResult first_error = NativeA630GmuOk;
    uint32_t value;

    gmu->phase = NativeA630GmuPhaseRestore;
    gmu->mismatches = 0;
    for (uint32_t index = gmu->boot_backed_up; index > 0; index--) {
        uint32_t at = index - 1;
        uint32_t offset = native_a630_word_offset(
            native_a630_gmu_boot_registers[at].word);

        if ((result = native_a630_gmu_write(io, NativeA630WindowGmu, offset,
            gmu->boot_backup[at])) != NativeA630GmuOk) {
            if (first_error == NativeA630GmuOk) {
                first_error = result;
            }
            continue;
        }
        if ((result = native_a630_gmu_read(gmu, io, NativeA630WindowGmu,
            offset, &value)) != NativeA630GmuOk) {
            if (first_error == NativeA630GmuOk) {
                first_error = result;
            }
            continue;
        }
        gmu->mismatches += value != gmu->boot_backup[at];
    }
    for (uint32_t index = gmu->itcm_backed_up; index > 0; index--) {
        uint32_t at = index - 1;
        uint32_t offset = NativeA630GmuItcmByteOffset + at * 4u;

        if ((result = native_a630_gmu_write(io, NativeA630WindowGmu, offset,
            gmu->itcm_backup[at])) != NativeA630GmuOk) {
            if (first_error == NativeA630GmuOk) {
                first_error = result;
            }
        }
    }
    for (uint32_t at = 0; at < gmu->itcm_backed_up; at++) {
        uint32_t offset = NativeA630GmuItcmByteOffset + at * 4u;

        if ((result = native_a630_gmu_read(gmu, io, NativeA630WindowGmu,
            offset, &value)) != NativeA630GmuOk) {
            if (first_error == NativeA630GmuOk) {
                first_error = result;
            }
            continue;
        }
        gmu->mismatches += value != gmu->itcm_backup[at];
    }
    if (first_error != NativeA630GmuOk) {
        return first_error;
    }
    return gmu->mismatches == 0 ? NativeA630GmuOk : NativeA630GmuRestore;
}

static enum NativeA630GmuResult
native_a630_gmu_fail(struct NativeA630Gmu *gmu, const struct NativeA630Io *io,
    enum NativeA630GmuResult result)
{
    enum NativeA630GmuResult restore;

    gmu->qualified = false;
    if (gmu->phase < NativeA630GmuPhaseBackup) {
        gmu->result = result;
        return result;
    }
    restore = native_a630_gmu_restore(gmu, io);
    gmu->result = restore == NativeA630GmuOk ? result : restore;
    return gmu->result;
}

enum NativeA630GmuResult
NativeA630GmuQualify(struct NativeA630Gmu *gmu, const struct NativeA630Io *io,
    const struct NativeA630Profile *profile, const void *firmware,
    size_t firmware_bytes)
{
    const uint8_t *bytes = (const uint8_t *)firmware;
    enum NativeA630GmuResult result;
    uint32_t reset;
    uint32_t gx;
    uint32_t value;

    if (gmu == NULL || io == NULL || profile == NULL || firmware == NULL) {
        return NativeA630GmuNull;
    }
    memset(gmu, 0, sizeof(*gmu));
    gmu->phase = NativeA630GmuPhaseValidate;
    if (NativeA630ValidateProfile(profile) != NativeA630ProfileOk) {
        gmu->result = NativeA630GmuProfile;
        return gmu->result;
    }
    if (!NativeA630FirmwareMatches(
        &profile->firmware[NativeA630FirmwareGmu], firmware,
        firmware_bytes)) {
        gmu->result = NativeA630GmuFirmware;
        return gmu->result;
    }

    gmu->phase = NativeA630GmuPhasePrecondition;
    if ((result = native_a630_gmu_read(gmu, io, NativeA630WindowGmu,
        native_a630_word_offset(NativeA630GmuCm3SysresetWord), &reset)) !=
        NativeA630GmuOk ||
        (result = native_a630_gmu_read(gmu, io, NativeA630WindowGpucc,
        GpuccGxGdscr, &gx)) != NativeA630GmuOk) {
        gmu->result = result;
        return result;
    }
    gmu->reset_before = reset;
    gmu->gx_gdscr = gx;
    if (reset != 1u ||
        (gx & (GdscPowerOn | GdscrSwCollapse)) != GdscrSwCollapse) {
        gmu->result = NativeA630GmuPrecondition;
        return gmu->result;
    }

    gmu->phase = NativeA630GmuPhaseBackup;
    gmu->firmware_words = NativeA630GmuFirmwareWords;
    gmu->boot_registers = NativeA630GmuBootRegisterCount;
    for (uint32_t at = 0; at < gmu->firmware_words; at++) {
        if ((result = native_a630_gmu_read(gmu, io, NativeA630WindowGmu,
            NativeA630GmuItcmByteOffset + at * 4u,
            &gmu->itcm_backup[at])) != NativeA630GmuOk) {
            return native_a630_gmu_fail(gmu, io, result);
        }
        gmu->itcm_backed_up++;
    }
    for (uint32_t at = 0; at < gmu->boot_registers; at++) {
        if ((result = native_a630_gmu_read(gmu, io, NativeA630WindowGmu,
            native_a630_word_offset(native_a630_gmu_boot_registers[at].word),
            &gmu->boot_backup[at])) != NativeA630GmuOk) {
            return native_a630_gmu_fail(gmu, io, result);
        }
        gmu->boot_backed_up++;
    }

    gmu->phase = NativeA630GmuPhaseFirmware;
    for (uint32_t at = 0; at < gmu->firmware_words; at++) {
        uint32_t word = native_a630_firmware_word(bytes, at);

        if ((result = native_a630_gmu_write(io, NativeA630WindowGmu,
            NativeA630GmuItcmByteOffset + at * 4u, word)) != NativeA630GmuOk) {
            return native_a630_gmu_fail(gmu, io, result);
        }
    }
    for (uint32_t at = 0; at < gmu->firmware_words; at++) {
        uint32_t want = native_a630_firmware_word(bytes, at);

        if ((result = native_a630_gmu_read(gmu, io, NativeA630WindowGmu,
            NativeA630GmuItcmByteOffset + at * 4u, &value)) != NativeA630GmuOk) {
            return native_a630_gmu_fail(gmu, io, result);
        }
        if (value != want) {
            gmu->first_bad_word = at;
            gmu->mismatches = 1;
            return native_a630_gmu_fail(gmu, io, NativeA630GmuReadback);
        }
    }

    gmu->phase = NativeA630GmuPhaseBootRegisters;
    gmu->mismatches = 0;
    for (uint32_t at = 0; at < gmu->boot_registers; at++) {
        uint32_t offset = native_a630_word_offset(
            native_a630_gmu_boot_registers[at].word);
        uint32_t want = native_a630_gmu_boot_registers[at].value;

        if (native_a630_gmu_boot_registers[at].word == GmuRpmhCtrlWord) {
            want |= gmu->boot_backup[at];
        }
        if ((result = native_a630_gmu_write(io, NativeA630WindowGmu, offset,
            want)) != NativeA630GmuOk ||
            (result = native_a630_gmu_read(gmu, io, NativeA630WindowGmu,
            offset, &value)) != NativeA630GmuOk) {
            return native_a630_gmu_fail(gmu, io, result);
        }
        if (value != want) {
            gmu->mismatches = 1;
            return native_a630_gmu_fail(gmu, io, NativeA630GmuReadback);
        }
    }

    if ((result = native_a630_gmu_restore(gmu, io)) != NativeA630GmuOk) {
        gmu->result = result;
        return result;
    }
    if ((result = native_a630_gmu_read(gmu, io, NativeA630WindowGmu,
        native_a630_word_offset(NativeA630GmuCm3SysresetWord), &value)) !=
        NativeA630GmuOk) {
        gmu->result = result;
        return result;
    }
    if (value != 1u) {
        gmu->result = NativeA630GmuPrecondition;
        return gmu->result;
    }

    gmu->qualified = true;
    gmu->phase = NativeA630GmuPhaseReady;
    gmu->result = NativeA630GmuOk;
    return gmu->result;
}
