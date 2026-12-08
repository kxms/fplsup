#include "color_menu_page.h"

#include "color_page_payload.h"

enum { STOCK_PAGE_BYTES = 33503, STOCK_POOL_BYTES = 176152 };
static const char label[] = FPL_LUT_LABEL;

static bool matches(const uint8_t *left, const uint8_t *right, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i)
        if (left[i] != right[i])
            return false;
    return true;
}

static void copy_bytes(uint8_t *target, const uint8_t *source, size_t bytes)
{
    while (bytes && ((uintptr_t)target & 3u)) {
        *target++ = *source++;
        --bytes;
    }
    if (!((uintptr_t)source & 3u)) {
        while (bytes >= sizeof(uint32_t)) {
            uint32_t word;
            __builtin_memcpy(&word, __builtin_assume_aligned(source, 4), sizeof word);
            __builtin_memcpy(__builtin_assume_aligned(target, 4), &word, sizeof word);
            source += sizeof word;
            target += sizeof word;
            bytes -= sizeof word;
        }
    }
    while (bytes) {
        *target++ = *source++;
        --bytes;
    }
}

static bool separate_buffer(const uint8_t *target, size_t bytes)
{
    const uintptr_t address = (uintptr_t)target;
    /* Keep generated UI resources in allocatable camera RAM, outside MAIN. */
    return (address >= UINT32_C(0x40000000) && address < UINT32_C(0x80000000) &&
            bytes <= UINT32_C(0x80000000) - address) ||
           (address >= UINT32_C(0xc4000000) && address < UINT32_C(0xc8000000) &&
            bytes <= UINT32_C(0xc8000000) - address);
}

bool fpl_lut_build_resource_page(uint8_t *page, size_t capacity, size_t page_bytes,
                                 const uint8_t *stock, size_t stock_bytes,
                                 const struct color_page_edit *edits, size_t count)
{
    if (!separate_buffer(page, capacity) || capacity < page_bytes || !stock || !edits)
        return false;
    const uintptr_t from = (uintptr_t)stock, to = (uintptr_t)page;
    if (stock_bytes > UINTPTR_MAX - from || (from < to + page_bytes && to < from + stock_bytes))
        return false;
    size_t input = 0, output = 0;
    for (size_t i = 0; i < count; ++i) {
        const struct color_page_edit *edit = &edits[i];
        if (edit->offset < input || edit->offset > stock_bytes ||
            edit->before_bytes > stock_bytes - edit->offset ||
            (edit->before_bytes && (!edit->before ||
             !matches(stock + edit->offset, edit->before, edit->before_bytes))) ||
            (edit->after_bytes && !edit->after) ||
            edit->offset - input > page_bytes - output)
            return false;
        output += edit->offset - input;
        if (edit->after_bytes > page_bytes - output)
            return false;
        output += edit->after_bytes;
        input = edit->offset + edit->before_bytes;
    }
    if (stock_bytes - input != page_bytes - output)
        return false;

    input = output = 0;
    for (size_t i = 0; i < count; ++i) {
        const struct color_page_edit *edit = &edits[i];
        const size_t gap = edit->offset - input;
        copy_bytes(page + output, stock + input, gap);
        copy_bytes(page + output + gap, edit->after, edit->after_bytes);
        output += gap + edit->after_bytes;
        input = edit->offset + edit->before_bytes;
    }
    copy_bytes(page + output, stock + input, stock_bytes - input);
    return true;
}

bool fpl_lut_color_build_page(uint8_t *page, size_t bytes)
{
    return fpl_lut_build_resource_page(page, bytes, FPL_COLOR_PAGE_BYTES,
        (const uint8_t *)(uintptr_t)0xc1d6e7e6u, STOCK_PAGE_BYTES,
        page_edits, sizeof page_edits / sizeof page_edits[0]);
}

bool fpl_lut_color_build_pool(uint8_t *pool, size_t bytes)
{
    const uint8_t *stock = (const uint8_t *)(uintptr_t)0xc18d01b4u;
    static const char page_name[] = "ColorButtonMenu";
    if (!separate_buffer(pool, bytes) || bytes < FPL_COLOR_POOL_BYTES || stock[STOCK_POOL_BYTES - 1] != 0 ||
        !matches(stock + 59780, (const uint8_t *)page_name, sizeof page_name))
        return false;
    copy_bytes(pool, stock, STOCK_POOL_BYTES);
    copy_bytes(pool + STOCK_POOL_BYTES, (const uint8_t *)label, sizeof label);
    for (size_t i = STOCK_POOL_BYTES + sizeof label; i < FPL_COLOR_POOL_BYTES; ++i)
        pool[i] = 0;
    return true;
}

const char *fpl_lut_color_localized_text(void *locale, const char *key)
{
    if (key) {
        for (size_t i = 0; key[i] == label[i]; ++i)
            if (!label[i])
                return "LUT";
    }
    const char *(*stock)(void *, const char *) =
        (const char *(*)(void *, const char *))(uintptr_t)0xc05e8039u;
    return stock(locale, key);
}
