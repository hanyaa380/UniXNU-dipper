/* SPDX-License-Identifier: MIT */
#include "NativeA630Io.h"

static struct NativeA630IoStorage *
native_a630_state(void *cookie)
{
    return (struct NativeA630IoStorage *)cookie;
}

static int
native_a630_checked(struct NativeA630IoStorage *state,
    enum NativeA630WindowKind window, size_t offset)
{
    const struct NativeA630WindowView *view;
    const struct NativeA630Window *limit;

    if (state == NULL || (unsigned)window >= NativeA630WindowCount ||
        (offset & 3u) != 0) {
        return 1;
    }
    view = &state->views[window];
    limit = &state->limits[window];
    if (view->base == NULL || offset > view->bytes ||
        view->bytes - offset < sizeof(uint32_t) ||
        offset > limit->bytes ||
        limit->bytes - offset < sizeof(uint32_t)) {
        return 1;
    }
    return 0;
}

static int
native_a630_checked64(struct NativeA630IoStorage *state,
    enum NativeA630WindowKind window, size_t offset)
{
    const struct NativeA630WindowView *view;
    const struct NativeA630Window *limit;

    if (state == NULL || (unsigned)window >= NativeA630WindowCount ||
        (offset & 7u) != 0) {
        return 1;
    }
    view = &state->views[window];
    limit = &state->limits[window];
    if (view->base == NULL ||
        (((uintptr_t)view->base + offset) & 7u) != 0 || offset > view->bytes ||
        view->bytes - offset < sizeof(uint64_t) ||
        offset > limit->bytes ||
        limit->bytes - offset < sizeof(uint64_t)) {
        return 1;
    }
    return 0;
}

static int
native_a630_read32(void *cookie, enum NativeA630WindowKind window,
    size_t offset, uint32_t *value)
{
    struct NativeA630IoStorage *state = native_a630_state(cookie);

    if (value == NULL || native_a630_checked(state, window, offset) != 0) {
        return 1;
    }
    *value = *(volatile uint32_t *)(state->views[window].base + offset);
    return 0;
}

static int
native_a630_read64(void *cookie, enum NativeA630WindowKind window,
    size_t offset, uint64_t *value)
{
    struct NativeA630IoStorage *state = native_a630_state(cookie);

    if (value == NULL || native_a630_checked64(state, window, offset) != 0) {
        return 1;
    }
    *value = *(volatile uint64_t *)(state->views[window].base + offset);
    return 0;
}

static int
native_a630_write32(void *cookie, enum NativeA630WindowKind window,
    size_t offset, uint32_t value)
{
    struct NativeA630IoStorage *state = native_a630_state(cookie);

    if (native_a630_checked(state, window, offset) != 0) {
        return 1;
    }
    *(volatile uint32_t *)(state->views[window].base + offset) = value;
    return 0;
}

static int
native_a630_write64(void *cookie, enum NativeA630WindowKind window,
    size_t offset, uint64_t value)
{
    struct NativeA630IoStorage *state = native_a630_state(cookie);

    if (native_a630_checked64(state, window, offset) != 0) {
        return 1;
    }
    *(volatile uint64_t *)(state->views[window].base + offset) = value;
    return 0;
}

static int
native_a630_barrier(void *cookie)
{
    if (cookie == NULL) {
        return 1;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return 0;
}

int
NativeA630IoBind(const struct NativeA630Profile *profile,
    const struct NativeA630WindowView views[NativeA630WindowCount],
    struct NativeA630IoStorage *storage, struct NativeA630Io *io)
{
    if (NativeA630ValidateProfile(profile) != NativeA630ProfileOk ||
        views == NULL || storage == NULL || io == NULL) {
        return 1;
    }
    for (size_t index = 0; index < NativeA630WindowCount; index++) {
        if (views[index].base == NULL || views[index].bytes < 4 ||
            views[index].bytes > profile->windows[index].bytes) {
            return 1;
        }
        storage->views[index] = views[index];
        storage->limits[index] = profile->windows[index];
    }
    io->cookie = storage;
    io->read32 = native_a630_read32;
    io->read64 = native_a630_read64;
    io->write32 = native_a630_write32;
    io->write64 = native_a630_write64;
    io->barrier = native_a630_barrier;
    return 0;
}

int
NativeA630IoRead32(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, size_t offset, uint32_t *value)
{
    if (io == NULL || io->read32 == NULL) {
        return 1;
    }
    return io->read32(io->cookie, window, offset, value);
}

int
NativeA630IoRead64(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, size_t offset, uint64_t *value)
{
    if (io == NULL || io->read64 == NULL) {
        return 1;
    }
    return io->read64(io->cookie, window, offset, value);
}

int
NativeA630IoWrite32(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, size_t offset, uint32_t value)
{
    if (io == NULL || io->write32 == NULL) {
        return 1;
    }
    return io->write32(io->cookie, window, offset, value);
}

int
NativeA630IoWrite64(const struct NativeA630Io *io,
    enum NativeA630WindowKind window, size_t offset, uint64_t value)
{
    if (io == NULL || io->write64 == NULL) {
        return 1;
    }
    return io->write64(io->cookie, window, offset, value);
}

int
NativeA630IoBarrier(const struct NativeA630Io *io)
{
    if (io == NULL || io->barrier == NULL) {
        return 1;
    }
    return io->barrier(io->cookie);
}
