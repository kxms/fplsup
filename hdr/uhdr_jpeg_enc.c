#include "uhdr_jpeg_enc.h"
#include "uhdr_math.h"

/* Standard JPEG Annex K.1 luminance quantization table */
static const uint8_t STD_LUM_QTABLE[64] = {
    16, 11, 10, 16, 24,  40,  51,  61,
    12, 12, 14, 19, 26,  58,  60,  55,
    14, 13, 16, 24, 40,  57,  69,  56,
    14, 17, 22, 29, 51,  87,  80,  62,
    18, 22, 37, 56, 68,  109, 103, 77,
    24, 35, 55, 64, 81,  104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101,
    72, 92, 95, 98, 112, 100, 103, 99
};

static const uint8_t ZIGZAG[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

static const uint8_t STD_DC_LUM_BITS[16] = {
    0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0
};
static const uint8_t STD_DC_LUM_VALS[12] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
};

static const uint8_t STD_AC_LUM_BITS[16] = {
    0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d
};
static const uint8_t STD_AC_LUM_VALS[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12,
    0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08,
    0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16,
    0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39,
    0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
    0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79,
    0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98,
    0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
    0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4,
    0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea,
    0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa
};

static const float AAN_SCALE[8] = {
    0.353553391f, 0.254897790f, 0.270598050f, 0.300672443f,
    0.353553391f, 0.449988112f, 0.653281482f, 1.281457724f
};

typedef struct {
    uint16_t code;
    uint8_t len;
} huff_entry_t;

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t pos;
    uint32_t bit_buf;
    int bit_cnt;
    int overflow;
} bit_writer_t;

static void build_huff_table(const uint8_t bits[16], const uint8_t *vals,
                             huff_entry_t *table, size_t table_size)
{
    uhdr_memset(table, 0, table_size * sizeof(huff_entry_t));
    uint32_t code = 0;
    size_t k = 0;
    for (int len = 1; len <= 16; ++len) {
        int count = bits[len - 1];
        for (int i = 0; i < count; ++i) {
            uint8_t sym = vals[k++];
            table[sym].code = (uint16_t)code;
            table[sym].len = (uint8_t)len;
            code++;
        }
        code <<= 1;
    }
}

static inline void bw_put_byte(bit_writer_t *bw, uint8_t b)
{
    if (bw->pos < bw->cap)
        bw->buf[bw->pos++] = b;
    else
        bw->overflow = 1;
}

static inline void bw_put_u16(bit_writer_t *bw, uint16_t v)
{
    bw_put_byte(bw, (uint8_t)(v >> 8));
    bw_put_byte(bw, (uint8_t)(v & 0xffu));
}

static inline void bw_put_bits(bit_writer_t *bw, uint32_t bits, int nbits)
{
    bw->bit_buf = (bw->bit_buf << nbits) | (bits & ((1u << nbits) - 1u));
    bw->bit_cnt += nbits;
    while (bw->bit_cnt >= 8) {
        bw->bit_cnt -= 8;
        uint8_t b = (uint8_t)(bw->bit_buf >> bw->bit_cnt);
        bw_put_byte(bw, b);
        if (b == 0xffu)
            bw_put_byte(bw, 0x00u);
    }
}

static inline void bw_flush_bits(bit_writer_t *bw)
{
    if (bw->bit_cnt > 0) {
        int pad = 8 - bw->bit_cnt;
        bw_put_bits(bw, (1u << pad) - 1u, pad);
    }
}

static inline int bit_size_i32(int32_t v)
{
    uint32_t av = (uint32_t)(v < 0 ? -v : v);
    if (!av) return 0;
    return 32 - __builtin_clz(av);
}

#ifdef __ARM_NEON
static inline void transpose_4x4_f32(float32x4_t *r0, float32x4_t *r1,
                                     float32x4_t *r2, float32x4_t *r3)
{
    float32x4x2_t t01 = vtrnq_f32(*r0, *r1);
    float32x4x2_t t23 = vtrnq_f32(*r2, *r3);
    *r0 = vcombine_f32(vget_low_f32(t01.val[0]), vget_low_f32(t23.val[0]));
    *r1 = vcombine_f32(vget_low_f32(t01.val[1]), vget_low_f32(t23.val[1]));
    *r2 = vcombine_f32(vget_high_f32(t01.val[0]), vget_high_f32(t23.val[0]));
    *r3 = vcombine_f32(vget_high_f32(t01.val[1]), vget_high_f32(t23.val[1]));
}

static inline void aan_1d_4wide(float32x4_t d[8])
{
    const float32x4_t va1 = vdupq_n_f32(0.707106781f);
    const float32x4_t va2 = vdupq_n_f32(0.541196100f);
    const float32x4_t va4 = vdupq_n_f32(1.306562965f);
    const float32x4_t va5 = vdupq_n_f32(0.382683433f);

    float32x4_t t0 = vaddq_f32(d[0], d[7]), t7 = vsubq_f32(d[0], d[7]);
    float32x4_t t1 = vaddq_f32(d[1], d[6]), t6 = vsubq_f32(d[1], d[6]);
    float32x4_t t2 = vaddq_f32(d[2], d[5]), t5 = vsubq_f32(d[2], d[5]);
    float32x4_t t3 = vaddq_f32(d[3], d[4]), t4 = vsubq_f32(d[3], d[4]);

    float32x4_t t10 = vaddq_f32(t0, t3), t13 = vsubq_f32(t0, t3);
    float32x4_t t11 = vaddq_f32(t1, t2), t12 = vsubq_f32(t1, t2);

    d[0] = vaddq_f32(t10, t11);
    d[4] = vsubq_f32(t10, t11);

    float32x4_t z1 = vmulq_f32(vaddq_f32(t12, t13), va1);
    d[2] = vaddq_f32(t13, z1);
    d[6] = vsubq_f32(t13, z1);

    float32x4_t s10 = vaddq_f32(t4, t5);
    float32x4_t s11 = vaddq_f32(t5, t6);
    float32x4_t s12 = vaddq_f32(t6, t7);

    float32x4_t z5 = vmulq_f32(vsubq_f32(s10, s12), va5);
    float32x4_t z2 = vmlaq_f32(z5, s10, va2);
    float32x4_t z4 = vmlaq_f32(z5, s12, va4);
    float32x4_t z3 = vmulq_f32(s11, va1);

    float32x4_t z11 = vaddq_f32(t7, z3);
    float32x4_t z13 = vsubq_f32(t7, z3);

    d[5] = vaddq_f32(z13, z2);
    d[3] = vsubq_f32(z13, z2);
    d[1] = vaddq_f32(z11, z4);
    d[7] = vsubq_f32(z11, z4);
}
#else
static inline void aan_1d_scalar(float d[8])
{
    float t0 = d[0] + d[7], t7 = d[0] - d[7];
    float t1 = d[1] + d[6], t6 = d[1] - d[6];
    float t2 = d[2] + d[5], t5 = d[2] - d[5];
    float t3 = d[3] + d[4], t4 = d[3] - d[4];

    float t10 = t0 + t3, t13 = t0 - t3;
    float t11 = t1 + t2, t12 = t1 - t2;

    d[0] = t10 + t11;
    d[4] = t10 - t11;

    float z1 = (t12 + t13) * 0.707106781f;
    d[2] = t13 + z1;
    d[6] = t13 - z1;

    float s10 = t4 + t5;
    float s11 = t5 + t6;
    float s12 = t6 + t7;

    float z5 = (s10 - s12) * 0.382683433f;
    float z2 = 0.541196100f * s10 + z5;
    float z4 = 1.306562965f * s12 + z5;
    float z3 = s11 * 0.707106781f;

    float z11 = t7 + z3;
    float z13 = t7 - z3;

    d[5] = z13 + z2;
    d[3] = z13 - z2;
    d[1] = z11 + z4;
    d[7] = z11 - z4;
}
#endif

static void fdct_quant_block(const uint8_t pixels[64], const float inv_q[64], int32_t out[64])
{
#ifdef __ARM_NEON
    float32x4_t L[8], R[8];
    const float32x4_t vbias = vdupq_n_f32(-128.0f);
    for (int r = 0; r < 8; ++r) {
        uint8x8_t b = vld1_u8(pixels + r * 8);
        uint16x8_t u16 = vmovl_u8(b);
        float32x4_t lo = vcvtq_f32_u32(vmovl_u16(vget_low_u16(u16)));
        float32x4_t hi = vcvtq_f32_u32(vmovl_u16(vget_high_u16(u16)));
        L[r] = vaddq_f32(lo, vbias);
        R[r] = vaddq_f32(hi, vbias);
    }
    /* Transpose 8x8 -> columns in L[0..7] (rows 0..3) and R[0..7] (rows 4..7) */
    transpose_4x4_f32(&L[0], &L[1], &L[2], &L[3]);
    transpose_4x4_f32(&L[4], &L[5], &L[6], &L[7]);
    transpose_4x4_f32(&R[0], &R[1], &R[2], &R[3]);
    transpose_4x4_f32(&R[4], &R[5], &R[6], &R[7]);

    float32x4_t C[8];
    /* First 4 rows (top half) across x=0..3 and x=4..7 simultaneously */
    for (int x = 0; x < 4; ++x)
        C[x] = L[x];
    for (int x = 0; x < 4; ++x)
        C[x + 4] = R[x];
    aan_1d_4wide(C);
    /* Transpose back top-left and top-right 4x4 */
    transpose_4x4_f32(&C[0], &C[1], &C[2], &C[3]);
    transpose_4x4_f32(&C[4], &C[5], &C[6], &C[7]);
    for (int r = 0; r < 4; ++r) {
        L[r] = C[r];
        R[r] = C[r + 4];
    }

    /* Bottom 4 rows */
    for (int x = 0; x < 4; ++x)
        C[x] = L[x + 4];
    for (int x = 0; x < 4; ++x)
        C[x + 4] = R[x + 4];
    aan_1d_4wide(C);
    transpose_4x4_f32(&C[0], &C[1], &C[2], &C[3]);
    transpose_4x4_f32(&C[4], &C[5], &C[6], &C[7]);
    for (int r = 0; r < 4; ++r) {
        L[r + 4] = C[r];
        R[r + 4] = C[r + 4];
    }

    /* Column 1D AAN on all 8 columns (4 at a time) */
    aan_1d_4wide(L);
    aan_1d_4wide(R);

    const float32x4_t vhalf = vdupq_n_f32(0.5f);
    const float32x4_t vneg_half = vdupq_n_f32(-0.5f);
    const float32x4_t vzero = vdupq_n_f32(0.0f);
    for (int r = 0; r < 8; ++r) {
        float32x4_t ql = vmulq_f32(L[r], vld1q_f32(inv_q + r * 8));
        float32x4_t qr = vmulq_f32(R[r], vld1q_f32(inv_q + r * 8 + 4));
        uint32x4_t nl = vcltq_f32(ql, vzero);
        uint32x4_t nr = vcltq_f32(qr, vzero);
        ql = vaddq_f32(ql, vbslq_f32(nl, vneg_half, vhalf));
        qr = vaddq_f32(qr, vbslq_f32(nr, vneg_half, vhalf));
        vst1q_s32(out + r * 8, vcvtq_s32_f32(ql));
        vst1q_s32(out + r * 8 + 4, vcvtq_s32_f32(qr));
    }
#else
    float work[64];
    for (int i = 0; i < 64; ++i)
        work[i] = (float)pixels[i] - 128.0f;

    for (int r = 0; r < 8; ++r)
        aan_1d_scalar(&work[r * 8]);

    for (int c = 0; c < 8; ++c) {
        float col[8];
        for (int r = 0; r < 8; ++r)
            col[r] = work[r * 8 + c];
        aan_1d_scalar(col);
        for (int r = 0; r < 8; ++r) {
            float v = col[r] * inv_q[r * 8 + c];
            out[r * 8 + c] = (int32_t)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
        }
    }
#endif
}

int uhdr_jpeg_encode_gray8(const uint8_t *gray, uint32_t width, uint32_t height,
                           uint32_t stride, int quality,
                           uint8_t *out_buf, size_t out_cap, size_t *out_bytes)
{
    if (!gray || !out_buf || !out_bytes || !width || !height || stride < width ||
        width > 65535u || height > 65535u)
        return -1;

    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    int qscale = quality < 50 ? (5000 / quality) : (200 - 2 * quality);

    uint8_t qtable[64];
    float inv_q[64];
    for (int i = 0; i < 64; ++i) {
        int val = ((int)STD_LUM_QTABLE[i] * qscale + 50) / 100;
        if (val < 1) val = 1;
        if (val > 255) val = 255;
        qtable[i] = (uint8_t)val;
    }
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            int idx = r * 8 + c;
            inv_q[idx] = (AAN_SCALE[r] * AAN_SCALE[c]) / (float)qtable[idx];
        }
    }

    huff_entry_t dc_lut[12];
    huff_entry_t ac_lut[256];
    build_huff_table(STD_DC_LUM_BITS, STD_DC_LUM_VALS, dc_lut, 12);
    build_huff_table(STD_AC_LUM_BITS, STD_AC_LUM_VALS, ac_lut, 256);

    bit_writer_t bw = {out_buf, out_cap, 0, 0, 0, 0};

    /* SOI */
    bw_put_u16(&bw, 0xffd8u);

    uint8_t zz[64];
    for (int i = 0; i < 64; ++i)
        zz[i] = ZIGZAG[i];

    /* DQT (1 table, 8-bit) */
    bw_put_u16(&bw, 0xffdbu);
    bw_put_u16(&bw, 67u);
    bw_put_byte(&bw, 0x00u);
    for (int i = 0; i < 64; ++i)
        bw_put_byte(&bw, qtable[zz[i]]);

    /* SOF0 (8-bit, 1 grayscale component) */
    bw_put_u16(&bw, 0xffc0u);
    bw_put_u16(&bw, 11u);
    bw_put_byte(&bw, 8u);
    bw_put_u16(&bw, (uint16_t)height);
    bw_put_u16(&bw, (uint16_t)width);
    bw_put_byte(&bw, 1u);
    bw_put_byte(&bw, 1u);
    bw_put_byte(&bw, 0x11u);
    bw_put_byte(&bw, 0u);

    /* DHT: DC table 0 */
    bw_put_u16(&bw, 0xffc4u);
    bw_put_u16(&bw, 2u + 1u + 16u + sizeof(STD_DC_LUM_VALS));
    bw_put_byte(&bw, 0x00u);
    for (int i = 0; i < 16; ++i)
        bw_put_byte(&bw, STD_DC_LUM_BITS[i]);
    for (size_t i = 0; i < sizeof(STD_DC_LUM_VALS); ++i)
        bw_put_byte(&bw, STD_DC_LUM_VALS[i]);

    /* DHT: AC table 0 */
    bw_put_u16(&bw, 0xffc4u);
    bw_put_u16(&bw, 2u + 1u + 16u + sizeof(STD_AC_LUM_VALS));
    bw_put_byte(&bw, 0x10u);
    for (int i = 0; i < 16; ++i)
        bw_put_byte(&bw, STD_AC_LUM_BITS[i]);
    for (size_t i = 0; i < sizeof(STD_AC_LUM_VALS); ++i)
        bw_put_byte(&bw, STD_AC_LUM_VALS[i]);

    /* SOS */
    bw_put_u16(&bw, 0xffdau);
    bw_put_u16(&bw, 8u);
    bw_put_byte(&bw, 1u);
    bw_put_byte(&bw, 1u);
    bw_put_byte(&bw, 0x00u);
    bw_put_byte(&bw, 0u);
    bw_put_byte(&bw, 63u);
    bw_put_byte(&bw, 0u);

    int32_t prev_dc = 0;
    uint8_t block[64];
    int32_t coeff[64];

    for (uint32_t by = 0; by < height; by += 8u) {
        uint32_t max_dy = height - by;
        if (max_dy > 8u) max_dy = 8u;
        for (uint32_t bx = 0; bx < width; bx += 8u) {
            uint32_t max_dx = width - bx;
            if (max_dx > 8u) max_dx = 8u;

            if (max_dx == 8u && max_dy == 8u) {
                for (uint32_t r = 0; r < 8u; ++r) {
                    const uint8_t *src = gray + (size_t)(by + r) * stride + bx;
                    uhdr_memcpy(block + r * 8u, src, 8u);
                }
            } else {
                for (uint32_t r = 0; r < 8u; ++r) {
                    uint32_t sr = r < max_dy ? r : max_dy - 1u;
                    const uint8_t *src = gray + (size_t)(by + sr) * stride + bx;
                    for (uint32_t c = 0; c < 8u; ++c) {
                        uint32_t sc = c < max_dx ? c : max_dx - 1u;
                        block[r * 8u + c] = src[sc];
                    }
                }
            }

            fdct_quant_block(block, inv_q, coeff);

            /* Encode DC */
            int32_t dc = coeff[0];
            int32_t diff = dc - prev_dc;
            prev_dc = dc;
            int s = bit_size_i32(diff);
            bw_put_bits(&bw, dc_lut[s].code, dc_lut[s].len);
            if (s > 0) {
                uint32_t bits = (uint32_t)(diff < 0 ? (diff - 1) : diff);
                bw_put_bits(&bw, bits, s);
            }

            /* Encode AC in zig-zag order */
            int last_nz = 0;
            for (int k = 63; k >= 1; --k) {
                if (coeff[zz[k]] != 0) {
                    last_nz = k;
                    break;
                }
            }
            int zero_run = 0;
            for (int k = 1; k <= last_nz; ++k) {
                int32_t ac = coeff[zz[k]];
                if (ac == 0) {
                    zero_run++;
                } else {
                    while (zero_run >= 16) {
                        bw_put_bits(&bw, ac_lut[0xf0u].code, ac_lut[0xf0u].len);
                        zero_run -= 16;
                    }
                    int ac_s = bit_size_i32(ac);
                    uint8_t sym = (uint8_t)((zero_run << 4) | ac_s);
                    bw_put_bits(&bw, ac_lut[sym].code, ac_lut[sym].len);
                    uint32_t bits = (uint32_t)(ac < 0 ? (ac - 1) : ac);
                    bw_put_bits(&bw, bits, ac_s);
                    zero_run = 0;
                }
            }
            if (last_nz < 63)
                bw_put_bits(&bw, ac_lut[0x00u].code, ac_lut[0x00u].len);

            if (bw.overflow)
                return -1;
        }
    }

    bw_flush_bits(&bw);
    bw_put_u16(&bw, 0xffd9u);
    if (bw.overflow)
        return -1;

    *out_bytes = bw.pos;
    return 0;
}
