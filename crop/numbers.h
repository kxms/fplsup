/* The size of a photo on the playback page. The camera shows width and height as one
 * picture each and looks it up by name; there is none for a size only the crops have.
 * Such a name gets the slot of a size this camera never writes (24 megapixels), and
 * that slot a picture put together from the digits of the camera's own pictures. */
#pragma once

enum { NUMBER_FIND = 0xc05dc068, NUMBER_HIGH = 38, NUMBER_WIDE = 96, NUMBER_EDGE = 2 };
static const struct { uint16_t number, slot; uint32_t picture; } numbers[] = {
    {8112, 6256, 0xc13e6cd4u}, {5392, 4784, 0xc13e0a04u}, {8128, 6000, 0xc13e583cu}, {5400, 5664, 0xc13e4404u}, {5328, 5344, 0xc13e2588u}, {3536, 4960, 0xc13e130cu},
    {2712, 4240, 0xc13dec20u}, {3280, 4000, 0xc13dbe0cu}, {2184, 3776, 0xc13d9304u}, {1096, 3520, 0xc13d7d88u},
    {2304, 3376, 0xc13d5e00u}, {1760, 2832, 0xc13d34f8u}, {1416, 2576, 0xc13d0b90u}, {712, 3008, 0xc13d3f98u},
};
/* Where each digit is: columns of the pictures 9520, 1648, 3776 and 824. */
static const struct { uint32_t picture; uint8_t from, to; } digits[10] = {
    {0xc13ebe10u, 66, 83}, {0xc13c588cu, 2, 11}, {0xc13ebe10u, 45, 61}, {0xc13d9304u, 3, 19}, {0xc13ea0d8u, 43, 62},
    {0xc13ebe10u, 24, 41}, {0xc13c588cu, 17, 34}, {0xc13d9304u, 24, 41}, {0xc13c588cu, 58, 76}, {0xc13ebe10u, 3, 20},
};
struct number {
    uint16_t stock[NUMBER_HIGH * NUMBER_WIDE];          /* a picture of the camera, unpacked */
    uint16_t drawn[NUMBER_HIGH * NUMBER_WIDE];
    uint8_t file[2 * NUMBER_HIGH * NUMBER_WIDE + 128];
    char name[24];
};
static const char number_name[] = "font_S_imageSize_";
enum { NUMBER_AT = sizeof number_name - 1 };

static void number_text(char *to, unsigned v)
{
    unsigned n = v > 999 ? 4 : 3;
    to[n] = 0;
    while (n) { to[--n] = (char)('0' + v % 10); v /= 10; }
}

/* Unpacks one LZ4 block of a picture; nothing outside the room for it is written. */
static void number_unpack(const uint8_t *in, uint32_t bytes, uint8_t *out, uint32_t room)
{
    const uint8_t *const end = in + bytes;
    uint32_t at = 0;
    while (in < end) {
        const unsigned token = *in++;
        for (unsigned part = 0; part < 2; part++) {
            uint32_t n = part ? token & 15 : token >> 4, back = 0;
            if (part) { if (in + 2 > end) return; back = in[0] | (uint32_t)in[1] << 8; in += 2; }
            if (n == 15) { unsigned more; do { if (in == end) return; more = *in++; n += more; } while (more == 255); }
            if (part) n += 4;
            if (n > room - at || (part ? !back || back > at : n > (uint32_t)(end - in))) return;
            for (; n; n--, at++) out[at] = part ? out[at - back] : *in++;
            if (!part && in == end) return;
        }
    }
}

/* The name the camera looks for, or the one of the slot for a size of the crops. */
static const char *number_find(struct number *s, const char *name)
{
    if (!s || !name) return name;
    for (unsigned i = 0; i < NUMBER_AT; i++) if (name[i] != number_name[i]) return name;
    unsigned v = 0, n = 0;
    for (const char *p = name + NUMBER_AT; *p; p++, n++) { if (n == 4 || *p < '0' || *p > '9') return name; v = 10 * v + (unsigned)(*p - '0'); }
    for (unsigned i = 0; i < sizeof numbers / sizeof *numbers; i++)
        if (numbers[i].number == v) {
            for (unsigned k = 0; k < NUMBER_AT; k++) s->name[k] = number_name[k];
            number_text(s->name + NUMBER_AT, numbers[i].slot);
            return s->name;
        }
    return name;
}

/* The picture file for a slot, or 0 if stock is none of them. */
static const uint32_t *number_picture(struct number *s, uint32_t stock)
{
    unsigned i = 0, wide = 0;
    while (i < sizeof numbers / sizeof *numbers && numbers[i].picture != stock) i++;
    if (!s || i == sizeof numbers / sizeof *numbers) return 0;
    char text[8];
    number_text(text, numbers[i].number);
    for (const char *p = text; *p; p++) {
        const unsigned d = (unsigned)(*p - '0'), from = digits[d].from - NUMBER_EDGE, n = digits[d].to + NUMBER_EDGE - from;
        const uint8_t *const file = (const uint8_t *)(uintptr_t)digits[d].picture;
        const unsigned across = file[8] | (unsigned)file[9] << 8;
        if (across > NUMBER_WIDE || file[10] != NUMBER_HIGH || wide + n > NUMBER_WIDE) return 0;
        number_unpack(file + 51, file[47] | (uint32_t)file[48] << 8, (uint8_t *)s->stock, 2 * NUMBER_HIGH * across);
        for (unsigned y = 0; y < NUMBER_HIGH; y++)
            for (unsigned x = 0; x < n; x++) s->drawn[y * NUMBER_WIDE + wide + x] = from + x < across ? s->stock[y * across + from + x] : 0;
        wide += n;
    }
    /* The camera's format around one LZ4 block that is all literals. */
    const uint32_t bytes = 2 * NUMBER_HIGH * wide;
    uint8_t *p = s->file;
    for (unsigned k = 0; k < 51; k++) p[k] = ((const uint8_t *)(uintptr_t)stock)[k];
    p[8] = (uint8_t)wide; p[9] = 0;
    uint32_t at = 51, rest = bytes - 15;
    p[at++] = 0xf0;
    for (; rest >= 255; rest -= 255) p[at++] = 255;
    p[at++] = (uint8_t)rest;
    for (unsigned y = 0; y < NUMBER_HIGH; y++)
        for (unsigned x = 0; x < wide; x++) { const uint16_t v = s->drawn[y * NUMBER_WIDE + x]; p[at++] = (uint8_t)v; p[at++] = (uint8_t)(v >> 8); }
    const uint32_t block = at - 51;
    for (unsigned k = 0; k < 4; k++) { p[47 + k] = (uint8_t)(block >> 8 * k); p[38 + k] = (uint8_t)((block + 19) >> 8 * k); p[4 + k] = (uint8_t)((block + 23) >> 8 * k); p[at++] = 0; }
    return (const uint32_t *)(void *)p;
}
