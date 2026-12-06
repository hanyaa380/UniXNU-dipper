/* SPDX-License-Identifier: MIT */
#include "NativeA630Rsc.h"

#include <string.h>

enum NativeA630RscRegion {
    NativeA630RscRegionRscc = 0,
    NativeA630RscRegionPdc,
    NativeA630RscRegionSequence
};

struct NativeA630RscWrite {
    uint8_t region;
    uint16_t word;
    uint32_t value;
};

enum {
    RsccGmuOffset = 0x23000u,
    RsccSequenceBusyWord = 0x101u,
    PdcEnableWord = 0x1140u,
    PdcEnable = 1u << 0,
    Cm3ResetWord = 0x5000u
};

static const struct NativeA630RscWrite native_a630_rsc_writes[
    NativeA630RscEntryCount] = {
    { NativeA630RscRegionRscc, 0x0004u, 1u << 24 },
    { NativeA630RscRegionRscc, 0x000bu, 1u },
    { NativeA630RscRegionRscc, 0x000eu, 0u },
    { NativeA630RscRegionRscc, 0x000du, 0u },
    { NativeA630RscRegionRscc, 0x0010u, 0u },
    { NativeA630RscRegionRscc, 0x000fu, 0u },
    { NativeA630RscRegionRscc, 0x0012u, 0x80000000u },
    { NativeA630RscRegionRscc, 0x0011u, 0u },
    { NativeA630RscRegionRscc, 0x0100u, 0u },
    { NativeA630RscRegionRscc, 0x0008u, 0x4520u },
    { NativeA630RscRegionRscc, 0x0009u, 0x4510u },
    { NativeA630RscRegionRscc, 0x000au, 0x4514u },
    { NativeA630RscRegionRscc, 0x0180u, 0xa7a506a0u },
    { NativeA630RscRegionRscc, 0x0181u, 0xa1e6a6e7u },
    { NativeA630RscRegionRscc, 0x0182u, 0xa2e081e1u },
    { NativeA630RscRegionRscc, 0x0183u, 0xe9a982e2u },
    { NativeA630RscRegionRscc, 0x0184u, 0x0020e8a8u },
    { NativeA630RscRegionSequence, 0x0000u, 0xfebea1e1u },
    { NativeA630RscRegionSequence, 0x0001u, 0xa5a4a3a2u },
    { NativeA630RscRegionSequence, 0x0002u, 0x8382a6e0u },
    { NativeA630RscRegionSequence, 0x0003u, 0xbce3e284u },
    { NativeA630RscRegionSequence, 0x0004u, 0x002081fcu },
    { NativeA630RscRegionPdc, 0x1573u, 7u },
    { NativeA630RscRegionPdc, 0x1574u, 0u },
    { NativeA630RscRegionPdc, 0x1572u, 0u },
    { NativeA630RscRegionPdc, 0x1575u, 0x10108u },
    { NativeA630RscRegionPdc, 0x1576u, 0x30010u },
    { NativeA630RscRegionPdc, 0x1577u, 1u },
    { NativeA630RscRegionPdc, 0x1579u, 0x10108u },
    { NativeA630RscRegionPdc, 0x157au, 0x30000u },
    { NativeA630RscRegionPdc, 0x157bu, 0u },
    { NativeA630RscRegionPdc, 0x157du, 0x10108u },
    { NativeA630RscRegionPdc, 0x157eu, 0x30080u },
    { NativeA630RscRegionPdc, 0x157fu, 0u },
    { NativeA630RscRegionPdc, 0x15d7u, 7u },
    { NativeA630RscRegionPdc, 0x15d8u, 0u },
    { NativeA630RscRegionPdc, 0x15d6u, 0u },
    { NativeA630RscRegionPdc, 0x15d9u, 0x10108u },
    { NativeA630RscRegionPdc, 0x15dau, 0x30010u },
    { NativeA630RscRegionPdc, 0x15dbu, 2u },
    { NativeA630RscRegionPdc, 0x15ddu, 0x10108u },
    { NativeA630RscRegionPdc, 0x15deu, 0x30000u },
    { NativeA630RscRegionPdc, 0x15dfu, 3u },
    { NativeA630RscRegionPdc, 0x15e1u, 0x10108u },
    { NativeA630RscRegionPdc, 0x15e2u, 0x30080u },
    { NativeA630RscRegionPdc, 0x15e3u, 3u },
    { NativeA630RscRegionPdc, 0x1148u, 0u },
    { NativeA630RscRegionPdc, 0x1140u, 0x80000001u }
};

static int
native_a630_rsc_read(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, uint32_t offset, uint32_t *value)
{
    return NativeA630IoRead32(io, window, offset, value);
}

static int
native_a630_rsc_write(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, uint32_t offset, uint32_t value)
{
    return NativeA630IoWrite32(io, window, offset, value);
}

static enum NativeA630WindowKind
native_a630_rsc_window(const struct NativeA630RscWrite *write)
{
    if (write->region == NativeA630RscRegionPdc) {
        return NativeA630WindowPdc;
    }
    return write->region == NativeA630RscRegionSequence ?
        NativeA630WindowPdcSequence : NativeA630WindowGmu;
}

static uint32_t
native_a630_rsc_word(const struct NativeA630RscWrite *write)
{
    return write->region == NativeA630RscRegionRscc ?
        RsccGmuOffset + (uint32_t)write->word * 4u :
        (uint32_t)write->word * 4u;
}

static uint32_t
native_a630_rsc_mask(const struct NativeA630RscWrite *write)
{
    if (write->region == NativeA630RscRegionRscc &&
        (write->word == 0x000du || write->word == 0x000fu ||
        write->word == 0x0011u)) {
        return 0u;
    }
    if (write->region == NativeA630RscRegionPdc &&
        (write->word == 0x1575u || write->word == 0x1579u ||
        write->word == 0x157du || write->word == 0x15d9u ||
        write->word == 0x15ddu || write->word == 0x15e1u)) {
        return ~0x8u;
    }
    return ~0u;
}

static enum NativeA630RscResult
native_a630_rsc_disable(struct NativeA630Rsc *rsc, const struct NativeA630Io *io)
{
    uint32_t value;

    if (native_a630_rsc_write(io, NativeA630WindowPdc, PdcEnableWord * 4u,
        rsc->old_enable & ~PdcEnable) != 0 ||
        NativeA630IoBarrier(io) != 0 ||
        native_a630_rsc_read(io, NativeA630WindowPdc, PdcEnableWord * 4u,
        &value) != 0) {
        return NativeA630RscIo;
    }
    return (value & PdcEnable) == 0 ? NativeA630RscOk :
        NativeA630RscPrecondition;
}

enum NativeA630RscResult
NativeA630RscProgram(struct NativeA630Rsc *rsc, const struct NativeA630Io *io,
    const struct NativeA630Profile *profile)
{
    enum NativeA630RscResult result = NativeA630RscOk;
    uint32_t reset;
    uint32_t busy;

    if (rsc == NULL || io == NULL || profile == NULL) {
        return NativeA630RscNull;
    }
    memset(rsc, 0, sizeof(*rsc));
    if (NativeA630ValidateProfile(profile) != NativeA630ProfileOk) {
        rsc->result = NativeA630RscProfile;
        return rsc->result;
    }
    if (native_a630_rsc_read(io, NativeA630WindowGmu, Cm3ResetWord * 4u,
        &reset) != 0 || native_a630_rsc_read(io, NativeA630WindowGmu,
        RsccGmuOffset + RsccSequenceBusyWord * 4u, &busy) != 0 ||
        native_a630_rsc_read(io, NativeA630WindowPdc, PdcEnableWord * 4u,
        &rsc->old_enable) != 0) {
        rsc->result = NativeA630RscIo;
        return rsc->result;
    }
    if (reset != 1u || busy != 0u) {
        rsc->result = NativeA630RscPrecondition;
        return rsc->result;
    }
    if ((result = native_a630_rsc_disable(rsc, io)) != NativeA630RscOk) {
        (void)native_a630_rsc_write(io, NativeA630WindowPdc,
            PdcEnableWord * 4u,
            rsc->old_enable);
        rsc->result = result;
        return rsc->result;
    }
    rsc->programmed = true;

    for (uint32_t at = 0; at < NativeA630RscEntryCount; at++) {
        const struct NativeA630RscWrite *write = &native_a630_rsc_writes[at];
        enum NativeA630WindowKind window = native_a630_rsc_window(write);
        uint32_t word = native_a630_rsc_word(write);
        uint32_t got;

        if (native_a630_rsc_read(io, window, word, &rsc->old_values[at]) != 0 ||
            native_a630_rsc_write(io, window, word, write->value) != 0 ||
            NativeA630IoBarrier(io) != 0 ||
            native_a630_rsc_read(io, window, word, &got) != 0) {
            result = NativeA630RscIo;
        } else if (((got ^ write->value) & native_a630_rsc_mask(write)) != 0) {
            rsc->mismatches++;
            result = NativeA630RscReadback;
        }
        rsc->written = at + 1;
        if (result != NativeA630RscOk) {
            break;
        }
    }
    if (result == NativeA630RscOk) {
        rsc->result = NativeA630RscOk;
        return rsc->result;
    }
    {
        enum NativeA630RscResult failure = result;

        result = NativeA630RscRestore(rsc, io, profile);
        rsc->result = result == NativeA630RscOk ? failure :
            NativeA630RscRollback;
    }
    return rsc->result;
}

enum NativeA630RscResult
NativeA630RscRestore(struct NativeA630Rsc *rsc, const struct NativeA630Io *io,
    const struct NativeA630Profile *profile)
{
    enum NativeA630RscResult result = NativeA630RscOk;
    uint32_t enabled;

    if (rsc == NULL || io == NULL || profile == NULL) {
        return NativeA630RscNull;
    }
    if (!rsc->programmed) {
        return rsc->restored ? NativeA630RscOk : NativeA630RscState;
    }
    if (native_a630_rsc_write(io, NativeA630WindowPdc, PdcEnableWord * 4u,
        rsc->old_enable & ~PdcEnable) != 0 || NativeA630IoBarrier(io) != 0 ||
        native_a630_rsc_read(io, NativeA630WindowPdc, PdcEnableWord * 4u,
        &enabled) != 0 || (enabled & PdcEnable) != 0) {
        rsc->result = NativeA630RscRollback;
        return rsc->result;
    }
    for (uint32_t index = rsc->written; index > 0; index--) {
        uint32_t at = index - 1;
        const struct NativeA630RscWrite *write = &native_a630_rsc_writes[at];
        enum NativeA630WindowKind window = native_a630_rsc_window(write);
        uint32_t word = native_a630_rsc_word(write);
        uint32_t got;

        if (native_a630_rsc_write(io, window, word, rsc->old_values[at]) != 0 ||
            NativeA630IoBarrier(io) != 0 ||
            native_a630_rsc_read(io, window, word, &got) != 0) {
            result = NativeA630RscIo;
            continue;
        }
        if (((got ^ rsc->old_values[at]) & native_a630_rsc_mask(write)) != 0) {
            rsc->restore_mismatches++;
            result = NativeA630RscRollback;
        }
    }
    if (native_a630_rsc_write(io, NativeA630WindowPdc, PdcEnableWord * 4u,
        rsc->old_enable) != 0 || NativeA630IoBarrier(io) != 0 ||
        native_a630_rsc_read(io, NativeA630WindowPdc, PdcEnableWord * 4u,
        &enabled) != 0) {
        result = NativeA630RscIo;
    } else if (enabled != rsc->old_enable) {
        rsc->restore_mismatches++;
        result = NativeA630RscRollback;
    }
    if (result == NativeA630RscOk || result == NativeA630RscRollback) {
        rsc->programmed = false;
        rsc->restored = result == NativeA630RscOk;
    }
    rsc->result = result;
    return rsc->result;
}

