#include "dng_slot_retirement.h"

struct dng_allocation_snapshot {
    uint32_t count, total_bytes, target_bytes;
    uint32_t arena_identity;
    bool target_present;
};

struct dng_allocation_ops {
    bool (*snapshot)(void *, uint32_t, struct dng_allocation_snapshot *);
    void (*release)(void *);
};

/* The same allocator arena must be held exclusive across both snapshots.
 * Snapshot failures before release leave the original image untouched. */
enum dng_image_release_result dng_release_checked(
    const struct dng_allocation_ops *ops, void *ctx, uint32_t address)
{
    struct dng_allocation_snapshot before = {0}, after = {0};
    if (!ops || !ops->snapshot || !ops->release || !address ||
        !ops->snapshot(ctx, address, &before) || !before.target_present ||
        !before.count || !before.target_bytes || before.target_bytes > before.total_bytes)
        return DNG_IMAGE_UNCHANGED;

    ops->release(ctx);
    if (!ops->snapshot(ctx, address, &after) || after.target_present ||
        after.arena_identity != before.arena_identity ||
        after.count != before.count - 1 ||
        after.total_bytes != before.total_bytes - before.target_bytes)
        return DNG_IMAGE_UNKNOWN;
    return DNG_IMAGE_FREED;
}

bool dng_class0_descriptor_matches(const uint32_t desc[4],
                                  uint32_t base, uint32_t bytes)
{
    return desc && base >= 0x40000040u && base < 0x80000000u &&
           bytes && bytes <= 0x80000000u - base &&
           desc[0] == base && desc[1] == 0 &&
           desc[2] == base && desc[3] == bytes;
}
