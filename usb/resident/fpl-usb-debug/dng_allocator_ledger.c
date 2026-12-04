#include "dng_allocation_release.c"

struct dng_ledger_view {
    uint32_t first, last, count, bytes;
    uint32_t arena_start, arena_end;
    bool leading_sentinel;
};

/* Decode an already fenced view with the native boundary sentinels. */
bool dng_ledger_snapshot(const struct dng_ledger_view *view, uint32_t image,
                          bool (*read_node)(void *, uint32_t, uint32_t[4]),
                          void *ctx, struct dng_allocation_snapshot *result)
{
    if (!view || !read_node || !result || image < 0x40000040u ||
        image >= 0x80000000u || view->count > 4096 ||
        view->arena_start >= view->arena_end)
        return false;

    uint32_t target = (image & ~63u) - 64;
    uint32_t node = view->first, previous = 0, total = 0, target_bytes = 0, previous_end = 0;
    uint32_t sentinel = view->arena_end - 64;
    if (view->leading_sentinel) {
        uint32_t words[4];
        if (node != view->arena_start || !read_node(ctx, node, words) ||
            words[0] != 0xdeadbeefu || words[1] != 64 || words[2])
            return false;
        previous = node;
        previous_end = node + 64;
        node = words[3];
    }
    for (uint32_t index = 0; index < view->count; ++index) {
        uint32_t words[4];
        if (!node || node == sentinel || (node & 63u) || node < view->arena_start ||
            node >= view->arena_end || view->arena_end - node < 64 ||
            (previous && (node <= previous || node < previous_end)) || !read_node(ctx, node, words) ||
            words[0] != 0xdeadbeefu || !words[1] ||
            words[1] > view->arena_end - node ||
            words[2] != previous || words[1] > UINT32_MAX - total)
            return false;
        total += words[1];
        if (node == target)
            target_bytes = words[1];
        previous = node;
        previous_end = node + words[1];
        node = words[3];
    }
    if (total != view->bytes)
        return false;
    if (view->leading_sentinel) {
        uint32_t words[4];
        if (node != sentinel || view->last != node || (node & 63u) ||
            node < view->arena_start || node >= view->arena_end ||
            (previous && (node <= previous || node < previous_end)) || view->arena_end - node < 64 ||
            !read_node(ctx, node, words) || words[0] != 0xdeadbeefu ||
            words[1] != 64 || words[2] != previous || words[3])
            return false;
    } else if (node || previous != view->last) {
        return false;
    }
    *result = (struct dng_allocation_snapshot){
        .count = view->count, .total_bytes = total, .target_bytes = target_bytes,
        .target_present = target_bytes != 0
    };
    return true;
}

/* Native c001d568..c001d5bc installs two 64-byte boundary nodes. */
bool dng_class0_snapshot(uint32_t image,
                         bool (*read_words)(void *, uint32_t, uint32_t[4]),
                         void *ctx, struct dng_allocation_snapshot *result)
{
    uint32_t arena[4], fields[4];
    if (!read_words || !read_words(ctx, 0xc30739d8u, arena) ||
        !arena[0] || arena[0] > UINT32_MAX - 27u ||
        (arena[0] & 3u) || !read_words(ctx, arena[0] + 12, fields))
        return false;
    if (fields[0] < 0x40000000u || fields[1] > 0x7fffffc0u ||
        ((fields[0] | fields[1]) & 63u) || fields[1] <= fields[0])
        return false;
    const struct dng_ledger_view view = {
        .first = fields[0], .last = fields[1], .count = fields[2], .bytes = fields[3],
        .arena_start = fields[0], .arena_end = fields[1] + 64, .leading_sentinel = 1,
    };
    if (!dng_ledger_snapshot(&view, image, read_words, ctx, result))
        return false;
    result->arena_identity = arena[0];
    return true;
}
