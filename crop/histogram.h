/* The histogram and waveform below an XPan or 21:9 picture, where the cine view
 * has them. The camera keeps the place twice: the frame in the live view page
 * (big-endian floats) and the curve in a table of the drawing code. Both change
 * just before the camera reads the page, so they always belong together. It
 * keeps one page at a time: after a menu or playback the live view is read again.
 * The loader has a page of its own for the medium size, with names for its HDR photos: a
 * copy, made before this file changes anything, that takes the camera's place as soon as
 * live view closes. So the page is looked for where the camera is about to read it. */
enum { PAGES = 2, PAGE_BYTES = 848, PAGE_OPEN = 0xc05e44d0, PAGE_PACKAGE = 0xc18d01a0 };

struct edit { uint16_t at, stock, low; };
enum { MEDIUM = 32, LARGE = 34 };
static const struct edit edits[MEDIUM + LARGE] = {
    {1, 762, 682}, {5, 177, 561}, {9, 256, 336}, {13, 110, 58}, {73, 256, 336}, {77, 110, 58},
    {135, 166, 336}, {145, 256, 336}, {175, 852, 682}, {185, 762, 682}, {215, 166, 336}, {225, 256, 336},
    {297, 762, 682}, {301, 177, 561}, {353, 82, 41}, {357, 252, 332}, {405, 55, 27}, {409, 252, 332},
    {457, 28, 13}, {461, 252, 332}, {605, 762, 682}, {609, 177, 561}, {613, 256, 336}, {617, 110, 58},
    {689, 256, 336}, {693, 110, 58}, {751, 166, 336}, {761, 256, 336}, {791, 852, 682}, {801, 762, 682},
    {831, 166, 336}, {841, 256, 336},
    /* the page with large letters */
    {3, 852, 682}, {7, 255, 561}, {11, 166, 336}, {15, 110, 58}, {75, 166, 336}, {79, 110, 58},
    {137, 852, 682}, {147, 762, 682}, {177, 166, 336}, {187, 256, 336}, {217, 166, 336}, {227, 256, 336},
    {299, 762, 682}, {303, 255, 561}, {307, 256, 336}, {311, 110, 58}, {355, 82, 41}, {359, 252, 332},
    {407, 55, 27}, {411, 252, 332}, {459, 28, 13}, {463, 252, 332}, {607, 852, 682}, {611, 255, 561},
    {615, 166, 336}, {619, 110, 58}, {691, 166, 336}, {695, 110, 58}, {753, 852, 682}, {763, 762, 682},
    {793, 166, 336}, {803, 256, 336}, {833, 166, 336}, {843, 256, 336},
};
static const struct page {
    char name[16];
    uint32_t begin, address, sum, curve;        /* the page, its part of it, the two places of the curve */
    uint32_t first, count, y;           /* its edits; the curve's place */
} pages[PAGES] = {
    {"LV_STILL_MEDIUM", 0xc1f29908u, 0xc1f4ff2cu, 0x433670b1u, 0xc2f3d428u, 0, MEDIUM, 179},
    {"LV_STILL_LARGE", 0xc1eda02cu, 0xc1f00670u, 0x3d059274u, 0xc2f3d458u, MEDIUM, LARGE, 257},
};
static const uint32_t low_curve[4] = {684, 563, 332, 54};       /* the same as in cine */

static uint32_t page_number(uint32_t v)     /* a whole number as the page has it */
{
    const uint32_t e = 31u - (uint32_t)__builtin_clz(v);
    return __builtin_bswap32((127u + e) << 23 | (v << (23u - e) & 0x7fffffu));
}
static void stock_curve(const struct page *p, unsigned kind, uint32_t *to)      /* histogram, waveform */
{
    to[0] = kind ? 764 : 854; to[1] = p->y; to[2] = kind ? 252 : 162; to[3] = 106;
}
static void page_edit(uint8_t *to, const struct page *p, bool low)
{
    for (unsigned i = 0; i < p->count; i++) {
        const struct edit *e = edits + p->first + i;
        const uint32_t v = page_number(low ? e->low : e->stock);
        for (unsigned b = 0; b < 4; b++) to[e->at + b] = (uint8_t)(v >> 8 * b);
    }
}
static SMALL bool page_claim(const struct service *svc, uint32_t *work)
{
    for (unsigned n = 0; n < PAGES; n++) {
        const struct page *p = pages + n;
        for (unsigned i = 0; i < PAGE_BYTES / 4; i++) work[i] = WORD(p->address + 4 * i);
        page_edit((uint8_t *)work, p, false);
        if (checksum(work, PAGE_BYTES / 4) != p->sum || svc->claim(svc, p->address, PAGE_BYTES, work, EXCLUSIVE) != 0) return false;
        for (unsigned kind = 0; kind < 2; kind++) {
            stock_curve(p, kind, work);
            if (svc->claim(svc, p->curve + 24 * kind, 16, work, EXCLUSIVE) != 0) return false;
        }
    }
    return true;
}
static void page_place(const struct page *p, bool low)
{
    page_edit((uint8_t *)(uintptr_t)p->address, p, low);
    for (unsigned kind = 0; kind < 2; kind++) {
        uint32_t place[4];
        stock_curve(p, kind, place);
        for (unsigned i = 0; i < 4; i++) WORD(p->curve + 24 * kind + 4 * i) = low ? low_curve[i] : place[i];
    }
}

static bool same_text(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static bool ui_ram(uint32_t at, uint32_t bytes) { return !(at & 3) && at >= 0xc3000000u && at <= 0xc8000000u - bytes; }
/* The histogram's part of a page, high or low. */
static SMALL bool page_same(const uint8_t *is, const struct page *p)
{
    const uint8_t *const stock = (const uint8_t *)(uintptr_t)p->address;
    const struct edit *e = edits + p->first, *const end = e + p->count;
    for (unsigned i = 0; i < PAGE_BYTES;) {
        if (e < end && e->at == i) {
            const uint32_t v = is[i] | (uint32_t)is[i + 1] << 8 | (uint32_t)is[i + 2] << 16 | (uint32_t)is[i + 3] << 24;
            if (v != page_number(e->stock) && v != page_number(e->low)) return false;
            i += 4; e++;
        } else {
            if (is[i] != stock[i]) return false;
            i++;
        }
    }
    return true;
}
/* Where that part is in what the camera reads next, or 0. page: name at 2, reader at 9; the reader's list as c05e44d0 uses it. */
static SMALL uint32_t page_part(const uint32_t *page, const struct page *p)
{
    enum { AROUND = 8192 };
    const uint32_t reader = page[9], count = ui_ram(reader, 0xb8) ? WORD(reader + 0xa8) : 0, list = count ? WORD(reader + 0xac) : 0;
    if (!count || count > 1024 || !ui_ram(list, 44 * count)) return 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t name = WORD(list + 44 * i + 4), begin = WORD(list + 44 * i + 8) + PAGE_PACKAGE;
        if (name < 0xc0000000u || name > 0xc8000000u - 64 || !same_text((const char *)(uintptr_t)name, p->name)) continue;
        if (begin == p->begin) return p->address;
        const uint32_t part = begin + (p->address - p->begin);
        if (begin < 0xc3000000u || begin > 0xc8000000u - 0x100000) return 0;
        for (uint32_t far = 0; far < AROUND; far++) {
            if (page_same((const uint8_t *)(uintptr_t)(part + far), p)) return part + far;
            if (page_same((const uint8_t *)(uintptr_t)(part - far), p)) return part - far;
        }
        return 0;
    }
    return 0;
}
