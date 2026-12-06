/* SPDX-License-Identifier: MIT */
#include "NativeA630GmuBoot.h"

#include <string.h>

enum {
    GpuccGxGdscr = 0x100cu,
    GdscPowerOn = 1u << 31,
    GdscrSwCollapse = 1u << 0,
    Cm3DtcmWord = 0x1c00u,
    DtcmSelectorWord = 0xff8u,
    AoHostMaskWord = 0x9306u,
    Gmu2HostMaskWord = 0x5193u,
    HfiStatusReady = 1u << 0,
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
    HfiQueueRxWatermarkOffset = 24u,
    HfiQueueTxWatermarkOffset = 28u,
    HfiQueueRxRequestOffset = 32u,
    InitPollCount = 1000u,
    InitPollMicroseconds = 100u,
    HaltPollCount = 100u,
    HaltPollMicroseconds = 10u,
    HfiPollCount = 1000u,
    HfiPollMicroseconds = 100u
};

static uint32_t
native_a630_boot_word_offset(uint32_t word)
{
    return word * 4u;
}

static enum NativeA630GmuBootResult
native_a630_boot_read(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, uint32_t offset, uint32_t *value)
{
    return NativeA630IoRead32(io, window, offset, value) == 0 ?
        NativeA630GmuBootOk : NativeA630GmuBootIo;
}

static enum NativeA630GmuBootResult
native_a630_boot_write(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, uint32_t offset, uint32_t value)
{
    return NativeA630IoWrite32(io, window, offset, value) == 0 ?
        NativeA630GmuBootOk : NativeA630GmuBootIo;
}

static enum NativeA630GmuBootResult
native_a630_boot_barrier(const struct NativeA630Io *io)
{
    return NativeA630IoBarrier(io) == 0 ? NativeA630GmuBootOk :
        NativeA630GmuBootIo;
}

static enum NativeA630GmuBootResult
native_a630_boot_wait(const struct NativeA630GmuBootConfig *config,
    uint32_t microseconds)
{
    return config->wait_us(config->wait_cookie, microseconds) == 0 ?
        NativeA630GmuBootOk : NativeA630GmuBootWait;
}

static enum NativeA630GmuBootResult
native_a630_boot_from_rsc(enum NativeA630RscResult result)
{
    switch (result) {
    case NativeA630RscOk:
        return NativeA630GmuBootOk;
    case NativeA630RscIo:
        return NativeA630GmuBootIo;
    case NativeA630RscReadback:
        return NativeA630GmuBootReadback;
    case NativeA630RscPrecondition:
        return NativeA630GmuBootPrecondition;
    case NativeA630RscNull:
    case NativeA630RscProfile:
        return NativeA630GmuBootProfile;
    default:
        return NativeA630GmuBootRestore;
    }
}

static bool
native_a630_boot_valid(const struct NativeA630GmuBootConfig *config)
{
    return config != NULL && config->profile != NULL && config->io != NULL &&
        config->qualification != NULL && config->firmware != NULL &&
        config->memory.prepare != NULL && config->memory.flush != NULL &&
        config->memory.release != NULL && config->wait_us != NULL;
}

static void
native_a630_hfi_store(volatile uint8_t *base, uint32_t offset, uint32_t value)
{
    *(volatile uint32_t *)(void *)(base + offset) = value;
}

static enum NativeA630GmuBootResult
native_a630_boot_sync(const struct NativeA630GmuBootConfig *config,
    const volatile void *base, size_t bytes)
{
    return config->memory.flush(config->memory.cookie, base, bytes) == 0 ?
        NativeA630GmuBootOk : NativeA630GmuBootMemory;
}

static enum NativeA630GmuBootResult
native_a630_prepare_hfi(struct NativeA630GmuBoot *boot)
{
    static const uint32_t ids[NativeA630GmuHfiQueueCount] = { 0u, 4u, 5u };
    const struct NativeA630GmuBootConfig *config = &boot->config;
    const struct NativeA630Profile *profile = config->profile;
    volatile uint8_t *hfi = boot->memory.hfi;
    uint32_t queue_count = NativeA630GmuHfiQueueCount;
    uint32_t table_bytes = NativeA630GmuHfiTableBytes +
        queue_count * NativeA630GmuHfiQueueBytes;

    if (hfi == NULL || boot->memory.hfi_bytes < profile->gmu_hfi_bytes ||
        boot->memory.log == NULL ||
        boot->memory.log_bytes < NativeA630GmuLogBytes ||
        profile->gmu_hfi_bytes < table_bytes) {
        return NativeA630GmuBootMemory;
    }
    for (uint32_t offset = 0; offset < profile->gmu_hfi_bytes; offset += 4u) {
        native_a630_hfi_store(hfi, offset, 0u);
    }
    for (uint32_t offset = 0; offset < NativeA630GmuLogBytes; offset += 4u) {
        native_a630_hfi_store(boot->memory.log, offset, 0u);
    }

    native_a630_hfi_store(hfi, HfiTableVersionOffset, 0u);
    native_a630_hfi_store(hfi, HfiTableSizeOffset, table_bytes);
    native_a630_hfi_store(hfi, HfiTableHeadOffset,
        NativeA630GmuHfiTableBytes / 4u);
    native_a630_hfi_store(hfi, HfiTableHeadSizeOffset,
        NativeA630GmuHfiQueueBytes / 4u);
    native_a630_hfi_store(hfi, HfiTableCountOffset, queue_count);
    native_a630_hfi_store(hfi, HfiTableActiveOffset, queue_count);
    for (uint32_t at = 0; at < queue_count; at++) {
        uint32_t queue = NativeA630GmuHfiTableBytes +
            at * NativeA630GmuHfiQueueBytes;

        native_a630_hfi_store(hfi, queue + HfiQueueStatusOffset, 1u);
        native_a630_hfi_store(hfi, queue + HfiQueueIovaOffset,
            (uint32_t)profile->gmu_hfi_iova + 0x1000u * (at + 1u));
        native_a630_hfi_store(hfi, queue + HfiQueueTypeOffset,
            (10u << 8) | ids[at]);
        native_a630_hfi_store(hfi, queue + HfiQueueSizeOffset, 0x1000u / 4u);
        native_a630_hfi_store(hfi, queue + HfiQueueRxWatermarkOffset, 1u);
        native_a630_hfi_store(hfi, queue + HfiQueueTxWatermarkOffset, 1u);
        native_a630_hfi_store(hfi, queue + HfiQueueRxRequestOffset, 1u);
    }
    if (native_a630_boot_sync(config, hfi, profile->gmu_hfi_bytes) !=
        NativeA630GmuBootOk) {
        return NativeA630GmuBootMemory;
    }
    return native_a630_boot_sync(config, boot->memory.log,
        NativeA630GmuLogBytes);
}

static enum NativeA630GmuBootResult
native_a630_boot_write_firmware(struct NativeA630GmuBoot *boot)
{
    const uint8_t *firmware = (const uint8_t *)boot->config.firmware;

    boot->phase = NativeA630GmuBootPhaseFirmware;
    for (uint32_t at = 0; at < NativeA630GmuFirmwareWords; at++) {
        const uint8_t *bytes = firmware + at * 4u;
        uint32_t value = (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
            (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
        uint32_t got;

        if (native_a630_boot_write(boot->config.io, NativeA630WindowGmu,
            NativeA630GmuItcmByteOffset + at * 4u, value) !=
            NativeA630GmuBootOk || native_a630_boot_read(boot->config.io,
            NativeA630WindowGmu, NativeA630GmuItcmByteOffset + at * 4u,
            &got) != NativeA630GmuBootOk) {
            return NativeA630GmuBootIo;
        }
        if (got != value) {
            return NativeA630GmuBootReadback;
        }
    }
    return NativeA630GmuBootOk;
}

static enum NativeA630GmuBootResult
native_a630_boot_write_registers(struct NativeA630GmuBoot *boot)
{
    const struct NativeA630Io *io = boot->config.io;

    boot->phase = NativeA630GmuBootPhaseBootRegisters;
    for (uint32_t at = 0; at < NativeA630GmuBootRegisterCount; at++) {
        const struct NativeA630GmuBootRegister *entry =
            &NativeA630GmuBootRegisters[at];
        uint32_t offset = native_a630_boot_word_offset(entry->word);
        uint32_t value;
        uint32_t got;

        if (native_a630_boot_read(io, NativeA630WindowGmu, offset, &value) !=
            NativeA630GmuBootOk) {
            return NativeA630GmuBootIo;
        }
        boot->boot_backup[at] = value;
        if ((entry->flags & NativeA630GmuBootRegisterMerge) != 0u) {
            value |= boot->boot_backup[at];
        } else {
            value = entry->value;
        }
        if (native_a630_boot_write(io, NativeA630WindowGmu, offset, value) !=
            NativeA630GmuBootOk || native_a630_boot_barrier(io) !=
            NativeA630GmuBootOk || native_a630_boot_read(io,
            NativeA630WindowGmu, offset, &got) != NativeA630GmuBootOk) {
            return NativeA630GmuBootIo;
        }
        boot->boot_written = at + 1u;
        if (got != value) {
            return NativeA630GmuBootReadback;
        }
    }
    return NativeA630GmuBootOk;
}

static enum NativeA630GmuBootResult
native_a630_boot_halt(struct NativeA630GmuBoot *boot)
{
    const struct NativeA630Io *io = boot->config.io;
    uint32_t value;

    boot->phase = NativeA630GmuBootPhaseHalt;
    if (native_a630_boot_write(io, NativeA630WindowGmu,
        native_a630_boot_word_offset(NativeA630GmuCm3SysresetWord), 1u) !=
        NativeA630GmuBootOk || native_a630_boot_barrier(io) !=
        NativeA630GmuBootOk) {
        return NativeA630GmuBootIo;
    }
    for (uint32_t at = 0; at < HaltPollCount; at++) {
        if (native_a630_boot_read(io, NativeA630WindowGmu,
            native_a630_boot_word_offset(NativeA630GmuCm3SysresetWord),
            &value) != NativeA630GmuBootOk) {
            return NativeA630GmuBootIo;
        }
        if (value == 1u) {
            boot->released = false;
            return NativeA630GmuBootOk;
        }
        if (native_a630_boot_wait(&boot->config, HaltPollMicroseconds) !=
            NativeA630GmuBootOk) {
            return NativeA630GmuBootWait;
        }
    }
    return NativeA630GmuBootTimeout;
}

static enum NativeA630GmuBootResult
native_a630_boot_restore_itcm(struct NativeA630GmuBoot *boot)
{
    const struct NativeA630Io *io = boot->config.io;
    const struct NativeA630Gmu *qualification = boot->config.qualification;
    uint32_t bad = 0;

    for (uint32_t index = NativeA630GmuFirmwareWords; index > 0; index--) {
        uint32_t at = index - 1u;

        if (native_a630_boot_write(io, NativeA630WindowGmu,
            NativeA630GmuItcmByteOffset + at * 4u,
            qualification->itcm_backup[at]) != NativeA630GmuBootOk) {
            bad++;
        }
    }
    for (uint32_t at = 0; at < NativeA630GmuFirmwareWords; at++) {
        uint32_t value;

        if (native_a630_boot_read(io, NativeA630WindowGmu,
            NativeA630GmuItcmByteOffset + at * 4u, &value) !=
            NativeA630GmuBootOk || value != qualification->itcm_backup[at]) {
            bad++;
        }
    }
    boot->restore_mismatches += bad;
    return bad == 0 ? NativeA630GmuBootOk : NativeA630GmuBootRestore;
}

static enum NativeA630GmuBootResult
native_a630_boot_restore_registers(struct NativeA630GmuBoot *boot)
{
    const struct NativeA630Io *io = boot->config.io;
    uint32_t bad = 0;

    for (uint32_t index = boot->boot_written; index > 0; index--) {
        uint32_t at = index - 1u;
        uint32_t offset = native_a630_boot_word_offset(
            NativeA630GmuBootRegisters[at].word);
        uint32_t got;

        if (native_a630_boot_write(io, NativeA630WindowGmu, offset,
            boot->boot_backup[at]) != NativeA630GmuBootOk ||
            native_a630_boot_read(io, NativeA630WindowGmu, offset, &got) !=
            NativeA630GmuBootOk || got != boot->boot_backup[at]) {
            bad++;
        }
    }
    boot->boot_written = 0;
    boot->restore_mismatches += bad;
    return bad == 0 ? NativeA630GmuBootOk : NativeA630GmuBootRestore;
}

static enum NativeA630GmuBootResult
native_a630_boot_restore_masks(struct NativeA630GmuBoot *boot)
{
    const struct NativeA630Io *io = boot->config.io;
    uint32_t ao;
    uint32_t gmu;
    enum NativeA630GmuBootResult result = NativeA630GmuBootOk;

    if (!boot->masks_changed) {
        return NativeA630GmuBootOk;
    }
    if (native_a630_boot_write(io, NativeA630WindowGmu,
        native_a630_boot_word_offset(AoHostMaskWord), boot->old_ao_mask) !=
        NativeA630GmuBootOk || native_a630_boot_write(io,
        NativeA630WindowGmu, native_a630_boot_word_offset(Gmu2HostMaskWord),
        boot->old_gmu_mask) != NativeA630GmuBootOk ||
        native_a630_boot_read(io, NativeA630WindowGmu,
        native_a630_boot_word_offset(AoHostMaskWord), &ao) !=
        NativeA630GmuBootOk || native_a630_boot_read(io,
        NativeA630WindowGmu, native_a630_boot_word_offset(Gmu2HostMaskWord),
        &gmu) != NativeA630GmuBootOk) {
        return NativeA630GmuBootIo;
    }
    boot->masks_changed = false;
    if (ao != boot->old_ao_mask || gmu != boot->old_gmu_mask) {
        boot->restore_mismatches++;
        result = NativeA630GmuBootRestore;
    }
    return result;
}

static enum NativeA630GmuBootResult
native_a630_boot_restore_hfi_init(struct NativeA630GmuBoot *boot)
{
    const struct NativeA630Io *io = boot->config.io;
    uint32_t value;

    if (!boot->hfi_init_changed) {
        return NativeA630GmuBootOk;
    }
    if (native_a630_boot_write(io, NativeA630WindowGmu,
        native_a630_boot_word_offset(NativeA630GmuHfiCtrlInitWord),
        boot->old_hfi_init) != NativeA630GmuBootOk ||
        native_a630_boot_read(io, NativeA630WindowGmu,
        native_a630_boot_word_offset(NativeA630GmuHfiCtrlInitWord), &value) !=
        NativeA630GmuBootOk) {
        return NativeA630GmuBootIo;
    }
    boot->hfi_init_changed = false;
    if (value != boot->old_hfi_init) {
        boot->restore_mismatches++;
        return NativeA630GmuBootRestore;
    }
    return NativeA630GmuBootOk;
}

static enum NativeA630GmuBootResult
native_a630_boot_cleanup(struct NativeA630GmuBoot *boot,
    enum NativeA630GmuBootResult failure)
{
    enum NativeA630GmuBootResult restore = NativeA630GmuBootOk;
    enum NativeA630GmuBootResult result;

    boot->phase = NativeA630GmuBootPhaseRestore;
    if (boot->released) {
        restore = native_a630_boot_halt(boot);
        if (restore != NativeA630GmuBootOk) {
            boot->result = NativeA630GmuBootRestore;
            return boot->result;
        }
    }
    if ((result = native_a630_boot_restore_itcm(boot)) != NativeA630GmuBootOk) {
        restore = result;
    }
    if (boot->rsc.programmed &&
        NativeA630RscRestore(&boot->rsc, boot->config.io,
        boot->config.profile) != NativeA630RscOk) {
        restore = NativeA630GmuBootRestore;
    }
    if ((result = native_a630_boot_restore_registers(boot)) !=
        NativeA630GmuBootOk) {
        restore = result;
    }
    if ((result = native_a630_boot_restore_masks(boot)) !=
        NativeA630GmuBootOk) {
        restore = result;
    }
    if ((result = native_a630_boot_restore_hfi_init(boot)) !=
        NativeA630GmuBootOk) {
        restore = result;
    }
    if (restore == NativeA630GmuBootOk && boot->memory_prepared) {
        if (boot->config.memory.release(boot->config.memory.cookie) != 0) {
            restore = NativeA630GmuBootMemory;
        } else {
            boot->memory_prepared = false;
        }
    }
    boot->running = false;
    boot->hfi_started = false;
    boot->result = restore == NativeA630GmuBootOk ? failure : restore;
    return boot->result;
}

enum NativeA630GmuBootResult
NativeA630GmuBootStart(struct NativeA630GmuBoot *boot,
    const struct NativeA630GmuBootConfig *config)
{
    enum NativeA630GmuBootResult result;
    uint32_t reset;
    uint32_t gx;

    if (boot == NULL || config == NULL) {
        return NativeA630GmuBootNull;
    }
    memset(boot, 0, sizeof(*boot));
    boot->phase = NativeA630GmuBootPhaseValidate;
    if (!native_a630_boot_valid(config)) {
        boot->result = NativeA630GmuBootNull;
        return boot->result;
    }
    boot->config = *config;
    if (NativeA630ValidateProfile(config->profile) != NativeA630ProfileOk) {
        boot->result = NativeA630GmuBootProfile;
        return boot->result;
    }
    if (!config->qualification->qualified ||
        config->qualification->result != NativeA630GmuOk ||
        config->qualification->phase != NativeA630GmuPhaseReady ||
        config->qualification->itcm_backed_up != NativeA630GmuFirmwareWords) {
        boot->result = NativeA630GmuBootState;
        return boot->result;
    }
    if (!NativeA630FirmwareMatches(
        &config->profile->firmware[NativeA630FirmwareGmu], config->firmware,
        config->firmware_bytes)) {
        boot->result = NativeA630GmuBootFirmware;
        return boot->result;
    }

    boot->phase = NativeA630GmuBootPhaseValidate;
    if (native_a630_boot_read(config->io, NativeA630WindowGmu,
        native_a630_boot_word_offset(NativeA630GmuCm3SysresetWord), &reset) !=
        NativeA630GmuBootOk || native_a630_boot_read(config->io,
        NativeA630WindowGpucc, GpuccGxGdscr, &gx) != NativeA630GmuBootOk) {
        boot->result = NativeA630GmuBootIo;
        return boot->result;
    }
    if (reset != 1u ||
        (gx & (GdscPowerOn | GdscrSwCollapse)) != GdscrSwCollapse) {
        boot->result = NativeA630GmuBootPrecondition;
        return boot->result;
    }

    boot->phase = NativeA630GmuBootPhaseMemory;
    if (config->memory.prepare(config->memory.cookie, config->profile,
        &boot->memory) != 0) {
        boot->result = NativeA630GmuBootMemory;
        return boot->result;
    }
    boot->memory_prepared = true;
    boot->phase = NativeA630GmuBootPhaseHfiMemory;
    if ((result = native_a630_prepare_hfi(boot)) != NativeA630GmuBootOk) {
        return native_a630_boot_cleanup(boot, result);
    }

    boot->phase = NativeA630GmuBootPhaseRsc;
    result = native_a630_boot_from_rsc(NativeA630RscProgram(&boot->rsc,
        config->io, config->profile));
    if (result != NativeA630GmuBootOk) {
        return native_a630_boot_cleanup(boot, result);
    }
    if ((result = native_a630_boot_write_firmware(boot)) !=
        NativeA630GmuBootOk) {
        return native_a630_boot_cleanup(boot, result);
    }
    if ((result = native_a630_boot_write_registers(boot)) !=
        NativeA630GmuBootOk) {
        return native_a630_boot_cleanup(boot, result);
    }

    boot->phase = NativeA630GmuBootPhaseRelease;
    if (native_a630_boot_read(config->io, NativeA630WindowGmu,
        native_a630_boot_word_offset(AoHostMaskWord), &boot->old_ao_mask) !=
        NativeA630GmuBootOk || native_a630_boot_read(config->io,
        NativeA630WindowGmu, native_a630_boot_word_offset(Gmu2HostMaskWord),
        &boot->old_gmu_mask) != NativeA630GmuBootOk ||
        native_a630_boot_write(config->io, NativeA630WindowGmu,
        native_a630_boot_word_offset(AoHostMaskWord), ~0u) !=
        NativeA630GmuBootOk || native_a630_boot_write(config->io,
        NativeA630WindowGmu, native_a630_boot_word_offset(Gmu2HostMaskWord),
        ~0u) != NativeA630GmuBootOk) {
        return native_a630_boot_cleanup(boot, NativeA630GmuBootIo);
    }
    boot->masks_changed = true;
    if (native_a630_boot_write(config->io, NativeA630WindowGmu,
        native_a630_boot_word_offset(NativeA630GmuCm3FwInitResultWord), 0u) !=
        NativeA630GmuBootOk || native_a630_boot_read(config->io,
        NativeA630WindowGmu, native_a630_boot_word_offset(Cm3DtcmWord) +
        DtcmSelectorWord * 4u, &boot->init_selector) !=
        NativeA630GmuBootOk) {
        return native_a630_boot_cleanup(boot, NativeA630GmuBootIo);
    }
    if (boot->init_selector <= 0x20010004u) {
        boot->init_mask = ~0u;
        boot->init_want = 0xbabefaceu;
    } else {
        boot->init_mask = 0x1ffu;
        boot->init_want = 0x100u;
    }

    boot->phase = NativeA630GmuBootPhaseFirmwareInit;
    boot->released = true;
    if (native_a630_boot_write(config->io, NativeA630WindowGmu,
        native_a630_boot_word_offset(NativeA630GmuCm3SysresetWord), 0u) !=
        NativeA630GmuBootOk || native_a630_boot_barrier(config->io) !=
        NativeA630GmuBootOk) {
        return native_a630_boot_cleanup(boot, NativeA630GmuBootIo);
    }
    for (uint32_t at = 0; at < InitPollCount; at++) {
        if (native_a630_boot_read(config->io, NativeA630WindowGmu,
            native_a630_boot_word_offset(NativeA630GmuCm3FwInitResultWord),
            &boot->init_result) != NativeA630GmuBootOk) {
            return native_a630_boot_cleanup(boot, NativeA630GmuBootIo);
        }
        if ((boot->init_result & boot->init_mask) == boot->init_want) {
            break;
        }
        if (native_a630_boot_wait(config, InitPollMicroseconds) !=
            NativeA630GmuBootOk) {
            return native_a630_boot_cleanup(boot, NativeA630GmuBootWait);
        }
    }
    if ((boot->init_result & boot->init_mask) != boot->init_want) {
        return native_a630_boot_cleanup(boot, NativeA630GmuBootTimeout);
    }

    boot->running = true;
    boot->phase = NativeA630GmuBootPhaseGx;
    boot->result = NativeA630GmuBootOk;
    return boot->result;
}

enum NativeA630GmuBootResult
NativeA630GmuBootStartHfi(struct NativeA630GmuBoot *boot)
{
    if (boot == NULL) {
        return NativeA630GmuBootNull;
    }
    if (!boot->running || boot->result != NativeA630GmuBootOk ||
        boot->phase != NativeA630GmuBootPhaseGx || boot->hfi_started) {
        return NativeA630GmuBootState;
    }
    boot->phase = NativeA630GmuBootPhaseHfi;
    if (native_a630_boot_read(boot->config.io, NativeA630WindowGmu,
        native_a630_boot_word_offset(NativeA630GmuHfiCtrlInitWord),
        &boot->old_hfi_init) != NativeA630GmuBootOk) {
        return NativeA630GmuBootIo;
    }
    if (native_a630_boot_write(boot->config.io, NativeA630WindowGmu,
        native_a630_boot_word_offset(NativeA630GmuHfiCtrlInitWord), 1u) !=
        NativeA630GmuBootOk) {
        return NativeA630GmuBootIo;
    }
    boot->hfi_init_changed = true;
    if (native_a630_boot_barrier(boot->config.io) != NativeA630GmuBootOk) {
        return NativeA630GmuBootIo;
    }
    for (uint32_t at = 0; at < HfiPollCount; at++) {
        if (native_a630_boot_read(boot->config.io, NativeA630WindowGmu,
            native_a630_boot_word_offset(NativeA630GmuHfiCtrlStatusWord),
            &boot->hfi_status) != NativeA630GmuBootOk) {
            return NativeA630GmuBootIo;
        }
        if ((boot->hfi_status & HfiStatusReady) != 0u) {
            boot->hfi_started = true;
            break;
        }
        if (native_a630_boot_wait(&boot->config, HfiPollMicroseconds) !=
            NativeA630GmuBootOk) {
            return NativeA630GmuBootWait;
        }
    }
    if (!boot->hfi_started) {
        return NativeA630GmuBootHfi;
    }
    boot->phase = NativeA630GmuBootPhaseRunning;
    return NativeA630GmuBootOk;
}

enum NativeA630GmuBootResult
NativeA630GmuBootStop(struct NativeA630GmuBoot *boot)
{
    enum NativeA630GmuBootResult restore;
    enum NativeA630GmuBootResult result = NativeA630GmuBootOk;

    if (boot == NULL) {
        return NativeA630GmuBootNull;
    }
    if (!boot->running || boot->result != NativeA630GmuBootOk) {
        return NativeA630GmuBootState;
    }
    boot->phase = NativeA630GmuBootPhaseHalt;
    if ((restore = native_a630_boot_restore_hfi_init(boot)) !=
        NativeA630GmuBootOk) {
        result = restore;
    }
    if (native_a630_boot_halt(boot) != NativeA630GmuBootOk) {
        boot->result = NativeA630GmuBootRestore;
        return boot->result;
    }
    if ((restore = native_a630_boot_restore_itcm(boot)) !=
        NativeA630GmuBootOk) {
        result = restore;
    }
    if (NativeA630RscRestore(&boot->rsc, boot->config.io,
        boot->config.profile) != NativeA630RscOk) {
        result = NativeA630GmuBootRestore;
    }
    if ((restore = native_a630_boot_restore_registers(boot)) !=
        NativeA630GmuBootOk) {
        result = restore;
    }
    if ((restore = native_a630_boot_restore_masks(boot)) !=
        NativeA630GmuBootOk) {
        result = restore;
    }
    if (result == NativeA630GmuBootOk && boot->memory_prepared) {
        if (boot->config.memory.release(boot->config.memory.cookie) != 0) {
            result = NativeA630GmuBootMemory;
        } else {
            boot->memory_prepared = false;
        }
    }
    boot->running = false;
    boot->hfi_started = false;
    boot->result = result;
    boot->phase = result == NativeA630GmuBootOk ? NativeA630GmuBootPhaseNone :
        NativeA630GmuBootPhaseRestore;
    return boot->result;
}

