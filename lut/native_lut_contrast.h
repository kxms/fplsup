/* Apply the stock neutral-relative contrast to the fitted RGB curves. */
#define LVB_CTR_LEVELS 11u
#define LVB_CTR_NEUTRAL 5u
#define LVB_CTR_GROUP (LVB_CTR_LEVELS * LVB_TABB)
#define LVB_CTR_MAP_BYTES ((LVB_TMAX + 1u) * sizeof(u16))

static const u16 *lvb_native_contrast_curve(u32 level) {
    u32 index = LVB_DONOR_BASE - LVB_CTR_NEUTRAL + level;
    return (const u16 *)(uintptr_t)lvb_rd(LVB_CURVES + index * 8u + 4u);
}

static void lvb_native_contrast_map(u16 map[LVB_TMAX + 1u], u32 level) {
    const u16 *base = lvb_native_contrast_curve(LVB_CTR_NEUTRAL);
    const u16 *curve = lvb_native_contrast_curve(level);
    u32 code = 0;
    for (u32 i = 0; i + 1u < LVB_N; i++) {
        u32 high = base[i + 1u];
        if (high <= code)
            continue;
        u32 low = base[i], span = high - low;
        u32 out = curve[i], rise = curve[i + 1u] - out;
        /* Step through the interpolated values with rounded integer division. */
        u32 remainder = span / 2u + (code - low) * rise;
        while (code < high) {
            while (remainder >= span) {
                remainder -= span;
                out++;
            }
            map[code++] = (u16)out;
            remainder += rise;
        }
    }
    for (; code <= LVB_TMAX; code++)
        map[code] = curve[LVB_N - 1u];
}

static void lvb_native_contrast_tables(struct lvb_set *S) {
    if (!S->native_contrast)
        return;
    u16 *scratch = (u16 *)((u8 *)(S + 1) + S->gs.ntab * LVB_CTR_GROUP);
    for (u32 level = 0; level < LVB_CTR_LEVELS; level++) {
        if (level == LVB_CTR_NEUTRAL)
            continue;
        lvb_native_contrast_map(scratch, level);
        for (u32 k = 0; k < S->gs.ntab; k++) {
            u16 *group = (u16 *)(uintptr_t)S->gs.tab[k];
            const u16 *neutral = group + LVB_CTR_NEUTRAL * (3u * LVB_N);
            u16 *target = group + level * (3u * LVB_N);
            for (u32 i = 0; i < 3u * LVB_N; i++) {
                u32 code = neutral[i];
                target[i] = scratch[code <= LVB_TMAX ? code : LVB_TMAX];
            }
        }
    }
}
