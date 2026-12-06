/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_PROFILE_H
#define NATIVE_A630_PROFILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bring-up profile for the Xiaomi Mi 8 Adreno 630 installation. This records
 * identities already observed on hardware; it does not grant MMIO access or
 * prove that a firmware image is authentic. */
enum {
    NativeA630ExpectedProfileVersion = 2,
    NativeA630GpuChipId = 0x06030001u,
    NativeA630GpuStream = 0u,
    NativeA630GmuStream = 5u,
    NativeA630GpuContextBank = 2u,
    NativeA630GmuContextBank = 1u,
    NativeA630GxVoteIndex = 3u,
    NativeA630MxVoteIndex = 3u,
    NativeA630GpuSmmuSlot = 1u,
    NativeA630GmuSmmuSlot = 0u,
    NativeA630SmmuInputBits = 39u,
    NativeA630SmmuOutputBits = 36u,
    NativeA630SmmuDefaultPollBudget = 1024u,
    NativeA630GmuFirmwareBytes = 0x8000u,
    NativeA630GmuFirmwareFnv1a = 0xc7fe81d5u,
    NativeA630SqeFirmwareBytes = 29988u,
    NativeA630SqeFirmwareFnv1a = 0xa408da75u,
    NativeA630ZapMdtBytes = 6684u,
    NativeA630ZapMdtFnv1a = 0x48c8fc22u,
    NativeA630ZapB02Bytes = 1820u,
    NativeA630ZapB02Fnv1a = 0xfba23a9fu,
    NativeA630GmuHfiBytes = 0x4000u,
    NativeA630WindowCount = 7u,
    NativeA630FirmwareCount = 4u
};

enum NativeA630WindowKind {
    NativeA630WindowGcc = 0,
    NativeA630WindowGpu,
    NativeA630WindowGpucc,
    NativeA630WindowGmu,
    NativeA630WindowSmmu,
    NativeA630WindowPdc,
    NativeA630WindowPdcSequence
};

enum NativeA630FirmwareKind {
    NativeA630FirmwareGmu = 0,
    NativeA630FirmwareSqe,
    NativeA630FirmwareZapMdt,
    NativeA630FirmwareZapB02
};

struct NativeA630Window {
    const char *name;
    uint64_t physical;
    uint64_t bytes;
};

struct NativeA630FirmwareIdentity {
    const char *name;
    uint32_t bytes;
    uint32_t fnv1a;
};

struct NativeA630Profile {
    uint32_t version;
    uint32_t chip_id;
    uint16_t gpu_stream;
    uint16_t gmu_stream;
    uint8_t gpu_context_bank;
    uint8_t gmu_context_bank;
    uint8_t gx_vote_index;
    uint8_t mx_vote_index;
    uint64_t gmu_log_iova;
    uint64_t gmu_hfi_iova;
    uint32_t gmu_hfi_bytes;
    uint32_t reserved;
    struct NativeA630Window windows[NativeA630WindowCount];
    struct NativeA630FirmwareIdentity firmware[NativeA630FirmwareCount];
};

enum NativeA630ProfileResult {
    NativeA630ProfileOk = 0,
    NativeA630ProfileNull,
    NativeA630ProfileVersionMismatch,
    NativeA630ProfileChip,
    NativeA630ProfileStream,
    NativeA630ProfileWindow,
    NativeA630ProfileFirmware,
    NativeA630ProfileIova
};

extern const struct NativeA630Profile NativeA630DefaultProfile;

uint32_t NativeA630Fnv1a32(const void *bytes, size_t length);

/* Checks internal invariants and the hardware identities pinned for this
 * board. Firmware data is checked separately by the function below. */
enum NativeA630ProfileResult NativeA630ValidateProfile(
    const struct NativeA630Profile *profile);

bool NativeA630FirmwareMatches(const struct NativeA630FirmwareIdentity *identity,
    const void *bytes, size_t length);

#ifdef __cplusplus
}
#endif

#endif
