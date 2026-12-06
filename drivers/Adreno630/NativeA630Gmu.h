/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_GMU_H
#define NATIVE_A630_GMU_H

#include "NativeA630Io.h"
#include "NativeA630Profile.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NativeA630GmuFirmwareWords = NativeA630GmuFirmwareBytes / 4u,
    NativeA630GmuBootRegisterCount = 15
};

enum NativeA630GmuBootRegisterFlags {
    NativeA630GmuBootRegisterMerge = 1u << 0
};

struct NativeA630GmuBootRegister {
    uint32_t word;
    uint32_t value;
    uint32_t flags;
};

extern const struct NativeA630GmuBootRegister
    NativeA630GmuBootRegisters[NativeA630GmuBootRegisterCount];

enum NativeA630GmuResult {
    NativeA630GmuOk = 0,
    NativeA630GmuNull,
    NativeA630GmuProfile,
    NativeA630GmuFirmware,
    NativeA630GmuPrecondition,
    NativeA630GmuIo,
    NativeA630GmuReadback,
    NativeA630GmuRestore,
    NativeA630GmuState
};

enum NativeA630GmuPhase {
    NativeA630GmuPhaseNone = 0,
    NativeA630GmuPhaseValidate = 1,
    NativeA630GmuPhasePrecondition = 2,
    NativeA630GmuPhaseBackup = 3,
    NativeA630GmuPhaseFirmware = 4,
    NativeA630GmuPhaseBootRegisters = 5,
    NativeA630GmuPhaseRestore = 6,
    NativeA630GmuPhaseReady = 7
};

struct NativeA630Gmu {
    uint32_t itcm_backup[NativeA630GmuFirmwareWords];
    uint32_t boot_backup[NativeA630GmuBootRegisterCount];
    uint32_t firmware_words;
    uint32_t boot_registers;
    uint32_t itcm_backed_up;
    uint32_t boot_backed_up;
    uint32_t first_bad_word;
    uint32_t mismatches;
    uint32_t reset_before;
    uint32_t gx_gdscr;
    enum NativeA630GmuResult result;
    enum NativeA630GmuPhase phase;
    bool qualified;
};

/* Qualifies the complete legacy A630 GMU image and boot register set while
 * CM3 is held in reset and GX is collapsed. The check backs up and restores
 * every word it changes, then verifies the restore. This object is large and
 * must have static or otherwise long-lived storage; it must not live on a
 * kernel stack. No firmware executes in this operation. */
enum NativeA630GmuResult NativeA630GmuQualify(struct NativeA630Gmu *gmu,
    const struct NativeA630Io *io, const struct NativeA630Profile *profile,
    const void *firmware, size_t firmware_bytes);

/* Legacy GMU register words used by qualification and the later cold start.
 * The ITCM name is explicitly a byte offset; the others are dword indexes. */
enum {
    NativeA630GmuItcmByteOffset = 0x3000u,
    NativeA630GmuCm3SysresetWord = 0x5000u,
    NativeA630GmuCm3BootConfigWord = 0x5001u,
    NativeA630GmuCm3FwInitResultWord = 0x501cu,
    NativeA630GmuCm3CfgWord = 0x502du,
    NativeA630GmuHfiCtrlStatusWord = 0x5180u,
    NativeA630GmuHfiCtrlInitWord = 0x5186u,
    NativeA630GmuAoCounterLoWord = 0x5088u,
    NativeA630GmuAoCounterHiWord = 0x5089u
};

#ifdef __cplusplus
}
#endif

#endif
