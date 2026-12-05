/* The stock YGAM curve runs after the LUT, in the ISP's 12-bit Y domain. */
struct native_tone_curve {
    i32 knot[17];
    i32 slope[17];
};

/* Later in the pinned upstream translation unit. */
static void conv_ygam(const i32 *points, u32 *words);

static int native_tone_decode(const u32 *words, struct native_tone_curve *curve) {
    if ((words[0] & 0xffffu) != 1u || words[0] >> 16 > 4095u || words[17] > 1023u)
        return 0;
    curve->knot[0] = (i32)(words[0] >> 16);
    for (u32 i = 0; i < 16; i++) {
        u32 knot = (words[1 + i / 2] >> (16 * (i & 1u))) & 0xffffu;
        u32 slope = (words[9 + i / 2] >> (16 * (i & 1u))) & 0xffffu;
        if (knot > 4096u || knot < (u32)curve->knot[i] || slope > 1023u)
            return 0;
        curve->knot[i + 1] = (i32)knot;
        curve->slope[i] = 2 * (i32)slope;
    }
    curve->slope[16] = 2 * (i32)words[17];
    return 1;
}

/* Hermite interpolation from the physical v533 samples. The input is a
 * 12-bit code, with curve knots every 256 codes. */
static i32 native_tone_eval(const struct native_tone_curve *curve, i32 input) {
    if (input >= 4096)
        return curve->knot[16];
    u32 segment = (u32)input >> 8;
    i32 t = input & 255;
    i32 left = curve->slope[segment], right = curve->slope[segment + 1];
    i32 delta = curve->knot[segment + 1] - curve->knot[segment];
    i32 cubic = left + right - 2 * delta;
    i32 quadratic = 3 * delta - 2 * left - right;
    return curve->knot[segment] + ((t * (left + ((t * (quadratic + ((t * cubic) >> 8))) >> 8))) >> 8);
}

static const u32 *native_tone_compose(const u32 *native, const u32 *lut, u32 *out) {
    if (!(native[0] & 1u))
        return lut;
    struct native_tone_curve stock, look;
    if (!native_tone_decode(native, &stock) || !native_tone_decode(lut, &look))
        return native;
    i32 points[17];
    /* JFT's endpoint convention retains the final fitted point. */
    look.knot[16] = look.knot[15] + look.slope[15] / 2 + (i32)lut[17] - 1;
    for (u32 i = 0; i < 17; i++) {
        i32 x = look.knot[i];
        i32 y = native_tone_eval(&stock, x < 0 ? 0 : x > 4095 ? 4095 : x);
        points[i] = y < 0 ? 0 : y > 4095 ? 4095 : y;
        if (i && points[i] < points[i - 1])
            points[i] = points[i - 1];
    }
    conv_ygam(points, out);
    return out;
}
