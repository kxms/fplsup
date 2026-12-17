#include "fused_bayer.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Pack an entire sensor row independently of the pair loader. */
static unsigned pixel(unsigned i, unsigned bits)
{
    return (i * 179u + 53u) % (1u << bits);
}

int main(void)
{
    uint8_t raw[64 * 32 * 2];
    uint16_t out[16 * 8 + 2];
    uint32_t table[13] = {0x1fff0800};
    const unsigned scales[] = {32768, 36864, 24576};
    for (unsigned fmt = 0; fmt < 3; ++fmt) {
        unsigned bits = 12 + fmt * 2, black = fmt ? 512 : 128;
        memset(raw, 0, sizeof raw);
        for (unsigned i = 0; i < 64 * 32; ++i) {
            unsigned p = pixel(i, bits);
            if (fmt == 2) {
                raw[i * 2] = (uint8_t)p;
                raw[i * 2 + 1] = (uint8_t)(p >> 8);
            } else {
                for (unsigned j = 0; j < bits; ++j) {
                    unsigned bit = i * bits + j;
                    raw[bit / 8] |= ((p >> (bits - j - 1)) & 1u) << (7 - bit % 8);
                }
            }
        }
        struct fused_args job = {raw, out + 1, table, fmt, 16, 8, 64, 32, 64, 32, 0, 0};
        for (unsigned m = 0; m < 3; ++m) {
            memset(out, 0xad, sizeof out);
            for (unsigned j = 1; j < 13; ++j)
                table[j] = scales[m] * 65537u;
            assert(hdr_fused(&job));
            assert(out[0] == 0xadad && out[129] == 0xadad);
            for (int i = 0; i < 128; ++i) {
                /* Round the positive source coordinate down before even alignment. */
                int x = (int)((32 * 32768 + (i % 16 * 4 - 30) * (int)scales[m]) / 32768);
                int y = (int)((16 * 32768 + (i / 16 * 4 - 14) * (int)scales[m]) / 32768);
                unsigned pos = (y < 0 ? 0 : y > 30 ? 30 : y & ~1) * 64 +
                               (x < 0 ? 0 : x > 62 ? 62 : x & ~1);
                unsigned sum = 2;
                for (unsigned j = 0; j < 4; ++j) {
                    unsigned v = pixel(pos + (j / 2) * 64 + j % 2, bits);
                    sum += v > black ? v - black : 0;
                }
                assert(out[i + 1] == sum / 4);
            }
        }
        table[1] = 0;
        assert(!hdr_fused(&job));
    }
    puts("Fused RAW12/14/16, black level, radial scaling, bounds and malformed table passed");
}
