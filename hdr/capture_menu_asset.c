#include "capture_menu_asset.h"

struct asset_reader {
    const uint8_t *next;
    size_t remaining;
};

static const uint8_t *take(struct asset_reader *reader, size_t bytes)
{
    if (bytes > reader->remaining)
        return NULL;
    const uint8_t *data = reader->next;
    reader->remaining -= bytes;
    reader->next += bytes;
    return data;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

bool fpl_hdr_menu_asset_read(const uint8_t *data, size_t bytes, uint32_t pool_bytes,
                             const struct fpl_lut_resource_page stock[FPL_HDR_QUALITY_PAGES],
                             struct fpl_lut_resource_page pages[FPL_HDR_QUALITY_PAGES],
                             struct color_page_edit *edits, size_t edit_capacity)
{
    if (!data || !stock || !pages || !edits || bytes > UINT32_MAX)
        return false;
    struct asset_reader reader = {data, bytes};
    const uint8_t *header = take(&reader, 16);
    if (!header || le32(header) != 0x31525148u || le32(header + 4) != bytes ||
        le32(header + 8) != FPL_HDR_QUALITY_PAGES || le32(header + 12) != pool_bytes)
        return false;

    struct fpl_lut_resource_page candidate[FPL_HDR_QUALITY_PAGES];
    size_t used = 0;
    for (unsigned i = 0; i < FPL_HDR_QUALITY_PAGES; ++i) {
        const uint8_t *page = take(&reader, 12);
        if (!page || !stock[i].name || !stock[i].stock_bytes || !stock[i].page_bytes ||
            le32(page) != stock[i].stock_bytes || le32(page + 4) != stock[i].page_bytes ||
            le32(page + 8) != stock[i].edit_count ||
            !stock[i].edit_count || stock[i].edit_count > edit_capacity - used)
            return false;
        candidate[i] = stock[i];
        candidate[i].edits = edits + used;
        size_t input = 0, output = 0;
        for (size_t j = 0; j < stock[i].edit_count; ++j) {
            const uint8_t *edit = take(&reader, 12);
            if (!edit)
                return false;
            const size_t offset = le32(edit);
            const size_t before_bytes = le32(edit + 4);
            const size_t after_bytes = le32(edit + 8);
            if (offset < input || offset > stock[i].stock_bytes ||
                before_bytes > stock[i].stock_bytes - offset ||
                offset - input > stock[i].page_bytes - output)
                return false;
            output += offset - input;
            if (after_bytes > stock[i].page_bytes - output)
                return false;
            const uint8_t *before = take(&reader, before_bytes);
            const uint8_t *after = take(&reader, after_bytes);
            if (!before || !after)
                return false;
            edits[used++] = (struct color_page_edit){offset, before, before_bytes, after, after_bytes};
            input = offset + before_bytes;
            output += after_bytes;
        }
        if (stock[i].stock_bytes - input != stock[i].page_bytes - output)
            return false;
    }
    if (reader.remaining)
        return false;
    for (unsigned i = 0; i < FPL_HDR_QUALITY_PAGES; ++i)
        pages[i] = candidate[i];
    return true;
}
