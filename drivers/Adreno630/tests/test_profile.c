/* SPDX-License-Identifier: MIT */
#include "NativeA630Profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

int
main(void)
{
    struct NativeA630Profile profile = NativeA630DefaultProfile;
    uint8_t firmware[NativeA630GmuFirmwareBytes];

    CHECK(NativeA630ValidateProfile(&NativeA630DefaultProfile) == NativeA630ProfileOk);
    CHECK(NativeA630ValidateProfile(NULL) == NativeA630ProfileNull);
    CHECK(NativeA630Fnv1a32("abc", 3) == 0x1a47e90bu);
    CHECK(NativeA630Fnv1a32(NULL, 0) == 0x811c9dc5u);
    CHECK(NativeA630Fnv1a32(NULL, 1) == 0);

    memset(firmware, 0x5a, sizeof(firmware));
    CHECK(NativeA630Fnv1a32(firmware, sizeof(firmware)) != 0);
    CHECK(!NativeA630FirmwareMatches(
        &NativeA630DefaultProfile.firmware[NativeA630FirmwareGmu], firmware,
        sizeof(firmware)));
    CHECK(!NativeA630FirmwareMatches(NULL, firmware, sizeof(firmware)));
    CHECK(!NativeA630FirmwareMatches(
        &NativeA630DefaultProfile.firmware[NativeA630FirmwareGmu], NULL,
        NativeA630GmuFirmwareBytes));
    CHECK(!NativeA630FirmwareMatches(
        &NativeA630DefaultProfile.firmware[NativeA630FirmwareGmu], firmware,
        sizeof(firmware) - 1));

    profile.version++;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileVersionMismatch);
    profile = NativeA630DefaultProfile;
    profile.chip_id = 0x06030002u;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileChip);
    profile = NativeA630DefaultProfile;
    profile.gpu_stream = profile.gmu_stream;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileStream);
    profile = NativeA630DefaultProfile;
    profile.gpu_context_bank = profile.gmu_context_bank;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileStream);
    profile = NativeA630DefaultProfile;
    profile.gx_vote_index++;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileStream);
    profile = NativeA630DefaultProfile;
    profile.mx_vote_index++;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileStream);
    profile = NativeA630DefaultProfile;
    profile.windows[NativeA630WindowGpucc].physical =
        profile.windows[NativeA630WindowGpu].physical;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileWindow);
    profile = NativeA630DefaultProfile;
    profile.windows[NativeA630WindowGmu].bytes = 0;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileWindow);
    profile = NativeA630DefaultProfile;
    profile.gmu_hfi_iova = profile.gmu_log_iova;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileIova);
    profile = NativeA630DefaultProfile;
    profile.firmware[NativeA630FirmwareSqe].fnv1a ^= 1u;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileFirmware);
    profile = NativeA630DefaultProfile;
    profile.firmware[NativeA630FirmwareZapMdt].bytes--;
    CHECK(NativeA630ValidateProfile(&profile) == NativeA630ProfileFirmware);

    puts("PASS: A630 profile, identity and firmware checks");
    return 0;
}
