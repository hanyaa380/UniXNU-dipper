/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_RSC_H
#define NATIVE_A630_RSC_H

#include "NativeA630Io.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NativeA630RscEntryCount = 48
};

enum NativeA630RscResult {
    NativeA630RscOk = 0,
    NativeA630RscNull,
    NativeA630RscProfile,
    NativeA630RscPrecondition,
    NativeA630RscIo,
    NativeA630RscReadback,
    NativeA630RscRollback,
    NativeA630RscState
};

/* Owns the complete observable state of one RSC/PDC table transaction. The
 * caller must not discard this object while the table remains programmed. */
struct NativeA630Rsc {
    uint32_t old_values[NativeA630RscEntryCount];
    uint32_t old_enable;
    uint32_t written;
    uint32_t mismatches;
    uint32_t restore_mismatches;
    enum NativeA630RscResult result;
    bool programmed;
    bool restored;
};

/* Programs the 48-entry A630 sleep/wakeup table from the qualified probe. The
 * operation requires CM3 to be held in reset and the RSCC sequencer to be
 * idle. Every changed word is backed up. On any failure the table is restored
 * before returning; if that rollback fails NativeA630RscRollback is returned. */
enum NativeA630RscResult NativeA630RscProgram(struct NativeA630Rsc *rsc,
    const struct NativeA630Io *io, const struct NativeA630Profile *profile);

/* Disables PDC while restoring every saved word in reverse order, then puts
 * the original PDC enable value back and verifies the result. */
enum NativeA630RscResult NativeA630RscRestore(struct NativeA630Rsc *rsc,
    const struct NativeA630Io *io, const struct NativeA630Profile *profile);

#ifdef __cplusplus
}
#endif

#endif
