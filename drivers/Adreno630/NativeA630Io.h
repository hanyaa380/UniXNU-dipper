/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_A630_IO_H
#define NATIVE_A630_IO_H

#include "NativeA630Profile.h"

#ifdef __cplusplus
extern "C" {
#endif

struct NativeA630WindowView {
    volatile uint8_t *base;
    size_t bytes;
};

struct NativeA630IoStorage {
    struct NativeA630WindowView views[NativeA630WindowCount];
    struct NativeA630Window limits[NativeA630WindowCount];
};

struct NativeA630Io {
    void *cookie;
    int (*read32)(void *cookie, enum NativeA630WindowKind window, size_t offset,
        uint32_t *value);
    int (*read64)(void *cookie, enum NativeA630WindowKind window, size_t offset,
        uint64_t *value);
    int (*write32)(void *cookie, enum NativeA630WindowKind window, size_t offset,
        uint32_t value);
    int (*write64)(void *cookie, enum NativeA630WindowKind window, size_t offset,
        uint64_t value);
    int (*barrier)(void *cookie);
};

/* Binds already-powered and exclusively owned windows. The adapter performs no
 * mapping, clocking, reset or power action. Every access must be aligned and
 * contained in the mapped view and the validated profile aperture. */
int NativeA630IoBind(const struct NativeA630Profile *profile,
    const struct NativeA630WindowView views[NativeA630WindowCount],
    struct NativeA630IoStorage *storage, struct NativeA630Io *io);

/* Convenience wrappers for callers that want the current adapter operations. */
int NativeA630IoRead32(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, size_t offset, uint32_t *value);
int NativeA630IoRead64(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, size_t offset, uint64_t *value);
int NativeA630IoWrite32(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, size_t offset, uint32_t value);
int NativeA630IoWrite64(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, size_t offset, uint64_t value);
int NativeA630IoBarrier(const struct NativeA630Io *io);

#ifdef __cplusplus
}
#endif

#endif
