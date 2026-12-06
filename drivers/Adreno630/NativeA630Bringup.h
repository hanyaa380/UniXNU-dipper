/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_BRINGUP_H
#define NATIVE_A630_BRINGUP_H

#include "NativeA630Profile.h"

#ifdef __cplusplus
extern "C" {
#endif

enum NativeA630Phase {
    NativeA630PhaseNone = 0,
    NativeA630PhaseReserved = 1,
    NativeA630PhaseGmuQualification = 2,
    NativeA630PhaseGmu = 3,
    NativeA630PhaseSmmu = 4,
    NativeA630PhaseCommandProcessor = 5,
    NativeA630PhaseRender = 6,
    NativeA630PhaseUserClient = 7,
    NativeA630PhaseReady = 8
};

/* Board operations own clocks, power domains, MMIO mappings, firmware memory
 * and SMMU stream leases. Core operations belong to the kernel driver and may
 * be satisfied later by the shared Adreno ring/CP/VM implementation. */
struct NativeA630BoardOps {
    void *cookie;
    int (*reserve)(void *cookie);
    int (*qualify_gmu)(void *cookie);
    int (*boot_gmu)(void *cookie);
    int (*program_smmu)(void *cookie);
    int (*quiesce)(void *cookie);
};

struct NativeA630CoreOps {
    void *cookie;
    int (*start_command_processor)(void *cookie);
    int (*render_known_image)(void *cookie);
    int (*publish_user_client)(void *cookie);
    int (*stop_command_processor)(void *cookie);
};

struct NativeA630FirmwareImages {
    const void *gmu;
    size_t gmu_bytes;
    const void *sqe;
    size_t sqe_bytes;
    const void *zap_mdt;
    size_t zap_mdt_bytes;
    const void *zap_b02;
    size_t zap_b02_bytes;
};

struct NativeA630BringupConfig {
    const struct NativeA630Profile *profile;
    struct NativeA630BoardOps board;
    struct NativeA630CoreOps core;
    struct NativeA630FirmwareImages firmware;
};

struct NativeA630BringupState {
    enum NativeA630Phase phase;
    int last_status;
    bool started;
    bool ready;
    bool failed;
    bool command_processor_started;
    bool quiesced;
};

/* Runs one bring-up attempt in the fixed order used by the official GPU
 * lifecycle. The GMU qualification callback must be side-effect free and
 * complete before the destructive cold start. No callback runs when the
 * profile or firmware identities fail. Any failure after reserve quiesces the
 * board and stops a started CP. */
int NativeA630BringupStart(struct NativeA630BringupState *state,
    const struct NativeA630BringupConfig *config);

/* Stops a ready device. Ordering is CP/model shutdown before board quiesce. */
int NativeA630BringupStop(struct NativeA630BringupState *state,
    const struct NativeA630BringupConfig *config);

#ifdef __cplusplus
}
#endif

#endif
