/* SPDX-License-Identifier: MIT */
#include "NativeA630Profile.h"

#include <string.h>

const struct NativeA630Profile NativeA630DefaultProfile = {
    .version = NativeA630ExpectedProfileVersion,
    .chip_id = NativeA630GpuChipId,
    .gpu_stream = NativeA630GpuStream,
    .gmu_stream = NativeA630GmuStream,
    .gpu_context_bank = NativeA630GpuContextBank,
    .gmu_context_bank = NativeA630GmuContextBank,
    .gx_vote_index = NativeA630GxVoteIndex,
    .mx_vote_index = NativeA630MxVoteIndex,
    .gmu_log_iova = 0x60005000ull,
    .gmu_hfi_iova = 0x60009000ull,
    .gmu_hfi_bytes = NativeA630GmuHfiBytes,
    .reserved = 0,
    .windows = {
        [NativeA630WindowGcc] = { "gcc", 0x00100000ull, 0x001f0000ull },
        [NativeA630WindowGpu] = { "gpu", 0x05000000ull, 0x00040000ull },
        [NativeA630WindowGpucc] = { "gpucc", 0x05090000ull, 0x00009000ull },
        [NativeA630WindowGmu] = { "gmu", 0x0506a000ull, 0x00030000ull },
        [NativeA630WindowSmmu] = { "smmu", 0x05040000ull, 0x00010000ull },
        [NativeA630WindowPdc] = { "pdc", 0x0b280000ull, 0x00010000ull },
        [NativeA630WindowPdcSequence] = { "pdc-sequence", 0x0b480000ull, 0x00010000ull }
    },
    .firmware = {
        [NativeA630FirmwareGmu] = { "a630_gmu.bin", NativeA630GmuFirmwareBytes,
            NativeA630GmuFirmwareFnv1a },
        [NativeA630FirmwareSqe] = { "a630_sqe.fw", NativeA630SqeFirmwareBytes,
            NativeA630SqeFirmwareFnv1a },
        [NativeA630FirmwareZapMdt] = { "a630_zap.mdt", NativeA630ZapMdtBytes,
            NativeA630ZapMdtFnv1a },
        [NativeA630FirmwareZapB02] = { "a630_zap.b02", NativeA630ZapB02Bytes,
            NativeA630ZapB02Fnv1a }
    }
};

uint32_t
NativeA630Fnv1a32(const void *bytes, size_t length)
{
    const uint8_t *at = (const uint8_t *)bytes;
    uint32_t value = 0x811c9dc5u;

    if (at == NULL && length != 0) {
        return 0;
    }
    for (size_t index = 0; index < length; index++) {
        value ^= at[index];
        value *= 0x01000193u;
    }
    return value;
}

static bool
native_a630_overlap(const struct NativeA630Window *left,
    const struct NativeA630Window *right)
{
    return left->physical < right->physical + right->bytes &&
        right->physical < left->physical + left->bytes;
}

enum NativeA630ProfileResult
NativeA630ValidateProfile(const struct NativeA630Profile *profile)
{
    if (profile == NULL) {
        return NativeA630ProfileNull;
    }
    if (profile->version != NativeA630ExpectedProfileVersion) {
        return NativeA630ProfileVersionMismatch;
    }
    if (profile->chip_id != NativeA630GpuChipId) {
        return NativeA630ProfileChip;
    }
    if (profile->gpu_stream != NativeA630GpuStream ||
        profile->gmu_stream != NativeA630GmuStream ||
        profile->gpu_stream == profile->gmu_stream ||
        profile->gpu_context_bank != NativeA630GpuContextBank ||
        profile->gmu_context_bank != NativeA630GmuContextBank ||
        profile->gpu_context_bank == profile->gmu_context_bank ||
        profile->gx_vote_index != NativeA630GxVoteIndex ||
        profile->mx_vote_index != NativeA630MxVoteIndex) {
        return NativeA630ProfileStream;
    }
    if (profile->gmu_hfi_bytes != NativeA630GmuHfiBytes ||
        profile->gmu_log_iova == profile->gmu_hfi_iova ||
        (profile->gmu_log_iova & 3u) != 0 ||
        (profile->gmu_hfi_iova & 3u) != 0 ||
        profile->gmu_hfi_iova > UINT32_MAX ||
        profile->gmu_hfi_bytes > UINT32_MAX - profile->gmu_hfi_iova) {
        return NativeA630ProfileIova;
    }
    for (size_t index = 0; index < NativeA630WindowCount; index++) {
        const struct NativeA630Window *window = &profile->windows[index];

        if (window->name == NULL || window->bytes == 0 ||
            (window->physical & 3u) != 0 ||
            window->physical > UINT64_MAX - window->bytes) {
            return NativeA630ProfileWindow;
        }
        for (size_t peer = 0; peer < index; peer++) {
            const bool declared_alias =
                (index == NativeA630WindowGmu && peer == NativeA630WindowGpucc) ||
                (index == NativeA630WindowGpucc && peer == NativeA630WindowGmu);

            /* The qualified GMU aperture contains the GPUCC alias. All other
             * overlaps indicate a stale or incorrectly transcribed window. */
            if (!declared_alias &&
                native_a630_overlap(window, &profile->windows[peer])) {
                return NativeA630ProfileWindow;
            }
        }
    }
    for (size_t index = 0; index < NativeA630FirmwareCount; index++) {
        const struct NativeA630FirmwareIdentity *firmware = &profile->firmware[index];

        if (firmware->name == NULL || firmware->bytes == 0 ||
            firmware->fnv1a == 0) {
            return NativeA630ProfileFirmware;
        }
    }
    if (profile->firmware[NativeA630FirmwareGmu].bytes != NativeA630GmuFirmwareBytes ||
        profile->firmware[NativeA630FirmwareGmu].fnv1a != NativeA630GmuFirmwareFnv1a ||
        profile->firmware[NativeA630FirmwareSqe].bytes != NativeA630SqeFirmwareBytes ||
        profile->firmware[NativeA630FirmwareSqe].fnv1a != NativeA630SqeFirmwareFnv1a ||
        profile->firmware[NativeA630FirmwareZapMdt].bytes != NativeA630ZapMdtBytes ||
        profile->firmware[NativeA630FirmwareZapMdt].fnv1a != NativeA630ZapMdtFnv1a ||
        profile->firmware[NativeA630FirmwareZapB02].bytes != NativeA630ZapB02Bytes ||
        profile->firmware[NativeA630FirmwareZapB02].fnv1a != NativeA630ZapB02Fnv1a) {
        return NativeA630ProfileFirmware;
    }
    return NativeA630ProfileOk;
}

bool
NativeA630FirmwareMatches(const struct NativeA630FirmwareIdentity *identity,
    const void *bytes, size_t length)
{
    if (identity == NULL || (bytes == NULL && length != 0) ||
        length != identity->bytes) {
        return false;
    }
    return NativeA630Fnv1a32(bytes, length) == identity->fnv1a;
}
