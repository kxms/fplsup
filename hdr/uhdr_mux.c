#include "uhdr_mux.h"
#include "uhdr_math.h"

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t pos;
    int overflow;
} mux_buf_t;

static inline void mb_put_u8(mux_buf_t *m, uint8_t v)
{
    if (m->pos < m->cap) m->buf[m->pos++] = v;
    else m->overflow = 1;
}

static inline void mb_put_be16(mux_buf_t *m, uint16_t v)
{
    mb_put_u8(m, (uint8_t)(v >> 8));
    mb_put_u8(m, (uint8_t)(v & 0xffu));
}

static inline void mb_put_be32(mux_buf_t *m, uint32_t v)
{
    mb_put_u8(m, (uint8_t)(v >> 24));
    mb_put_u8(m, (uint8_t)((v >> 16) & 0xffu));
    mb_put_u8(m, (uint8_t)((v >> 8) & 0xffu));
    mb_put_u8(m, (uint8_t)(v & 0xffu));
}

static inline void mb_put_le16(mux_buf_t *m, uint16_t v)
{
    mb_put_u8(m, (uint8_t)(v & 0xffu));
    mb_put_u8(m, (uint8_t)(v >> 8));
}

static inline void mb_put_le32(mux_buf_t *m, uint32_t v)
{
    mb_put_u8(m, (uint8_t)(v & 0xffu));
    mb_put_u8(m, (uint8_t)((v >> 8) & 0xffu));
    mb_put_u8(m, (uint8_t)((v >> 16) & 0xffu));
    mb_put_u8(m, (uint8_t)(v >> 24));
}

static void mb_put_bytes(mux_buf_t *m, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; ++i)
        mb_put_u8(m, p[i]);
}

static void mb_put_str(mux_buf_t *m, const char *s)
{
    while (*s)
        mb_put_u8(m, (uint8_t)*s++);
}

static void mb_put_u32_dec(mux_buf_t *m, uint32_t v)
{
    char tmp[16];
    int n = 0;
    if (v == 0) {
        mb_put_u8(m, '0');
        return;
    }
    while (v > 0 && n < 16) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0)
        mb_put_u8(m, (uint8_t)tmp[--n]);
}

static void mb_put_fixed6(mux_buf_t *m, float v)
{
    if (v < 0.0f) {
        mb_put_u8(m, '-');
        v = -v;
    }
    if (v > 1000.0f) v = 1000.0f;
    uint32_t scaled = (uint32_t)(v * 1000000.0f + 0.5f);
    uint32_t whole = scaled / 1000000u;
    uint32_t frac = scaled % 1000000u;
    mb_put_u32_dec(m, whole);
    mb_put_u8(m, '.');
    uint32_t div = 100000u;
    for (int i = 0; i < 6; ++i) {
        mb_put_u8(m, (uint8_t)('0' + (frac / div) % 10u));
        div /= 10u;
    }
}

size_t uhdr_mux_find_insert_offset(const uint8_t *primary_jpeg, size_t primary_len)
{
    if (!primary_jpeg || primary_len < 4u)
        return 0;
    if (primary_jpeg[0] != 0xffu || primary_jpeg[1] != 0xd8u)
        return 0;

    size_t pos = 2u;
    /* Advance past initial APP0 (JFIF) and APP1 (Exif) markers so Exif stays first */
    while (pos + 4u <= primary_len) {
        if (primary_jpeg[pos] != 0xffu)
            break;
        uint8_t marker = primary_jpeg[pos + 1u];
        if (marker == 0xe0u || marker == 0xe1u) {
            uint16_t seg_len = (uint16_t)(((uint16_t)primary_jpeg[pos + 2u] << 8) |
                                          primary_jpeg[pos + 3u]);
            if (seg_len < 2u || pos + 2u + seg_len > primary_len)
                break;
            /* Keep Exif APP1 and JFIF APP0 before our injected XMP/MPF */
            if (marker == 0xe0u ||
                (seg_len >= 8u &&
                 primary_jpeg[pos + 4u] == 'E' && primary_jpeg[pos + 5u] == 'x' &&
                 primary_jpeg[pos + 6u] == 'i' && primary_jpeg[pos + 7u] == 'f')) {
                pos += 2u + seg_len;
                continue;
            }
        }
        break;
    }
    return pos;
}

static int build_gm_meta(const uhdr_metadata_t *meta, uint8_t *out, size_t cap, size_t *out_len)
{
    mux_buf_t m = {out, cap, 0, 0};

    /* Start with secondary JPEG SOI so chunk[3] can be prepended cleanly */
    mb_put_be16(&m, 0xffd8u);

    /* 1. APP1 XMP (hdrgm) */
    mb_put_be16(&m, 0xffe1u);
    size_t app1_len_pos = m.pos;
    mb_put_be16(&m, 0u);
    mb_put_bytes(&m, "http://ns.adobe.com/xap/1.0/", 29u); /* includes NUL */

    mb_put_str(&m,
        "<?xpacket begin=\"\xef\xbb\xbf\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
        "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
        " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
        "  <rdf:Description rdf:about=\"\"\n"
        "    xmlns:hdrgm=\"http://ns.adobe.com/hdr-gain-map/1.0/\"\n"
        "    hdrgm:Version=\"1.0\"\n"
        "    hdrgm:GainMapMin=\"");
    mb_put_fixed6(&m, meta->gain_map_min);
    mb_put_str(&m, "\"\n    hdrgm:GainMapMax=\"");
    mb_put_fixed6(&m, meta->gain_map_max);
    mb_put_str(&m, "\"\n    hdrgm:Gamma=\"");
    mb_put_fixed6(&m, meta->gamma);
    mb_put_str(&m, "\"\n    hdrgm:OffsetSDR=\"");
    mb_put_fixed6(&m, meta->offset_sdr);
    mb_put_str(&m, "\"\n    hdrgm:OffsetHDR=\"");
    mb_put_fixed6(&m, meta->offset_hdr);
    mb_put_str(&m, "\"\n    hdrgm:HDRCapacityMin=\"");
    mb_put_fixed6(&m, meta->hdr_capacity_min);
    mb_put_str(&m, "\"\n    hdrgm:HDRCapacityMax=\"");
    mb_put_fixed6(&m, meta->hdr_capacity_max);
    mb_put_str(&m,
        "\"\n    hdrgm:BaseRenditionIsHDR=\"False\"/>\n"
        " </rdf:RDF>\n"
        "</x:xmpmeta>\n"
        "<?xpacket end=\"w\"?>");

    size_t app1_len = m.pos - app1_len_pos;
    if (app1_len > 65535u) return -1;
    m.buf[app1_len_pos + 0u] = (uint8_t)(app1_len >> 8);
    m.buf[app1_len_pos + 1u] = (uint8_t)(app1_len & 0xffu);

    /* 2. APP2 ISO 21496-1 GainMapMetadata */
    mb_put_be16(&m, 0xffe2u);
    size_t app2_len_pos = m.pos;
    mb_put_be16(&m, 0u);
    mb_put_bytes(&m, "urn:iso:std:iso:ts:21496:-1", 28u); /* includes NUL */

    mb_put_be16(&m, 0u);   /* minimum_version */
    mb_put_be16(&m, 0u);   /* writer_version  */
    mb_put_u8(&m, 0x40u);  /* flags: is_multichannel=0, use_base_colour_space=1 */

    const uint32_t denom = 65536u;
    uint32_t base_hr_n = (uint32_t)(meta->hdr_capacity_min * (float)denom + 0.5f);
    uint32_t alt_hr_n  = (uint32_t)(meta->hdr_capacity_max * (float)denom + 0.5f);
    int32_t gm_min_n   = (int32_t)(meta->gain_map_min * (float)denom +
                                   (meta->gain_map_min >= 0.0f ? 0.5f : -0.5f));
    int32_t gm_max_n   = (int32_t)(meta->gain_map_max * (float)denom +
                                   (meta->gain_map_max >= 0.0f ? 0.5f : -0.5f));
    uint32_t gamma_n   = (uint32_t)(meta->gamma * (float)denom + 0.5f);
    int32_t off_sdr_n  = (int32_t)(meta->offset_sdr * (float)denom + 0.5f);
    int32_t off_hdr_n  = (int32_t)(meta->offset_hdr * (float)denom + 0.5f);

    /* base_hdr_headroom, alternate_hdr_headroom (u32 / u32) */
    mb_put_be32(&m, base_hr_n); mb_put_be32(&m, denom);
    mb_put_be32(&m, alt_hr_n);  mb_put_be32(&m, denom);
    /* channel 0: gain_map_min (s32/u32), gain_map_max (s32/u32), gamma (u32/u32),
       base_offset (s32/u32), alternate_offset (s32/u32) */
    mb_put_be32(&m, (uint32_t)gm_min_n);  mb_put_be32(&m, denom);
    mb_put_be32(&m, (uint32_t)gm_max_n);  mb_put_be32(&m, denom);
    mb_put_be32(&m, gamma_n);             mb_put_be32(&m, denom);
    mb_put_be32(&m, (uint32_t)off_sdr_n); mb_put_be32(&m, denom);
    mb_put_be32(&m, (uint32_t)off_hdr_n); mb_put_be32(&m, denom);

    size_t app2_len = m.pos - app2_len_pos;
    if (app2_len > 65535u) return -1;
    m.buf[app2_len_pos + 0u] = (uint8_t)(app2_len >> 8);
    m.buf[app2_len_pos + 1u] = (uint8_t)(app2_len & 0xffu);

    if (m.overflow)
        return -1;
    *out_len = m.pos;
    return 0;
}

static int build_primary_meta(size_t primary_orig_len, size_t split_off,
                              size_t decorated_gm_len,
                              uint8_t *out, size_t cap, size_t *out_len)
{
    mux_buf_t m = {out, cap, 0, 0};

    /* 1. APP1 XMP (GContainer Directory + hdrgm:Version="1.0") */
    mb_put_be16(&m, 0xffe1u);
    size_t app1_len_pos = m.pos;
    mb_put_be16(&m, 0u);
    mb_put_bytes(&m, "http://ns.adobe.com/xap/1.0/", 29u);

    mb_put_str(&m,
        "<?xpacket begin=\"\xef\xbb\xbf\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
        "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
        " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
        "  <rdf:Description rdf:about=\"\"\n"
        "    xmlns:hdrgm=\"http://ns.adobe.com/hdr-gain-map/1.0/\"\n"
        "    xmlns:Container=\"http://ns.google.com/photos/1.0/container/\"\n"
        "    xmlns:Item=\"http://ns.google.com/photos/1.0/container/item/\"\n"
        "    hdrgm:Version=\"1.0\">\n"
        "   <Container:Directory>\n"
        "    <rdf:Seq>\n"
        "     <rdf:li rdf:parseType=\"Resource\">\n"
        "      <Container:Item\n"
        "        Item:Semantic=\"Primary\"\n"
        "        Item:Mime=\"image/jpeg\"/>\n"
        "     </rdf:li>\n"
        "     <rdf:li rdf:parseType=\"Resource\">\n"
        "      <Container:Item\n"
        "        Item:Semantic=\"GainMap\"\n"
        "        Item:Mime=\"image/jpeg\"\n"
        "        Item:Length=\"");
    mb_put_u32_dec(&m, (uint32_t)decorated_gm_len);
    mb_put_str(&m,
        "\"/>\n"
        "     </rdf:li>\n"
        "    </rdf:Seq>\n"
        "   </Container:Directory>\n"
        "  </rdf:Description>\n"
        " </rdf:RDF>\n"
        "</x:xmpmeta>\n"
        "<?xpacket end=\"w\"?>");

    size_t app1_len = m.pos - app1_len_pos;
    if (app1_len > 65535u) return -1;
    m.buf[app1_len_pos + 0u] = (uint8_t)(app1_len >> 8);
    m.buf[app1_len_pos + 1u] = (uint8_t)(app1_len & 0xffu);

    /* 2. APP2 ISO 21496-1 primary version indicator (4 zero bytes) */
    mb_put_be16(&m, 0xffe2u);
    mb_put_be16(&m, 2u + 28u + 4u);
    mb_put_bytes(&m, "urn:iso:std:iso:ts:21496:-1", 28u);
    mb_put_be32(&m, 0u);

    /* 3. APP2 MPF (CIPA DC-007) */
    mb_put_be16(&m, 0xffe2u);
    size_t mpf_len_pos = m.pos;
    mb_put_be16(&m, 0u);
    mb_put_bytes(&m, "MPF\0", 4u);

    size_t mpf_tiff_start = m.pos;
    /* Little-endian TIFF header */
    mb_put_bytes(&m, "II", 2u);
    mb_put_le16(&m, 0x002au);
    mb_put_le32(&m, 8u);

    /* IFD0: 3 tags (0xB000 MPFVersion, 0xB001 NumberOfImages, 0xB002 MPEntry) */
    mb_put_le16(&m, 3u);
    /* Tag 0xB000: MPFVersion = "0100" */
    mb_put_le16(&m, 0xb000u); mb_put_le16(&m, 7u); mb_put_le32(&m, 4u);
    mb_put_bytes(&m, "0100", 4u);
    /* Tag 0xB001: NumberOfImages = 2 */
    mb_put_le16(&m, 0xb001u); mb_put_le16(&m, 4u); mb_put_le32(&m, 1u);
    mb_put_le32(&m, 2u);
    /* Tag 0xB002: MPEntry (32 bytes at offset 50 from TIFF header) */
    mb_put_le16(&m, 0xb002u); mb_put_le16(&m, 7u); mb_put_le32(&m, 32u);
    mb_put_le32(&m, 50u);
    /* Next IFD offset = 0 */
    mb_put_le32(&m, 0u);

    /* Reserve space for 2 MPEntry structs (32 bytes), fill after knowing total primary_meta len */
    size_t entries_pos = m.pos;
    for (int i = 0; i < 32; ++i)
        mb_put_u8(&m, 0u);

    size_t mpf_len = m.pos - mpf_len_pos;
    if (mpf_len > 65535u) return -1;
    m.buf[mpf_len_pos + 0u] = (uint8_t)(mpf_len >> 8);
    m.buf[mpf_len_pos + 1u] = (uint8_t)(mpf_len & 0xffu);

    if (m.overflow)
        return -1;

    size_t total_inj = m.pos;
    uint32_t primary_total = (uint32_t)(primary_orig_len + total_inj);
    uint32_t gm_offset_from_tiff = (uint32_t)(primary_total - (split_off + mpf_tiff_start));

    /* Fill MPEntry[0] (Primary) and MPEntry[1] (GainMap) */
    mux_buf_t em = {m.buf + entries_pos, 32u, 0, 0};
    /* Entry 0: Representative + Baseline MP Primary (0x20030000) */
    mb_put_le32(&em, 0x20030000u);
    mb_put_le32(&em, primary_total);
    mb_put_le32(&em, 0u);
    mb_put_le16(&em, 0u);
    mb_put_le16(&em, 0u);
    /* Entry 1: Undefined/GainMap (0x00000000) */
    mb_put_le32(&em, 0x00000000u);
    mb_put_le32(&em, (uint32_t)decorated_gm_len);
    mb_put_le32(&em, gm_offset_from_tiff);
    mb_put_le16(&em, 0u);
    mb_put_le16(&em, 0u);

    *out_len = total_inj;
    return 0;
}

int uhdr_mux_build_meta_blocks(size_t primary_total_len, size_t split_off,
                               size_t raw_gm_len, const uhdr_metadata_t *meta,
                               uhdr_mux_scratch_t *scratch)
{
    if (!meta || !scratch || !split_off || split_off > primary_total_len || raw_gm_len < 4u)
        return -1;
    if (build_gm_meta(meta, scratch->gm_meta, sizeof(scratch->gm_meta), &scratch->gm_meta_len) != 0)
        return -1;
    size_t decorated_gm_len = scratch->gm_meta_len + (raw_gm_len - 2u);
    if (build_primary_meta(primary_total_len, split_off, decorated_gm_len,
                           scratch->primary_meta, sizeof(scratch->primary_meta),
                           &scratch->primary_meta_len) != 0)
        return -1;
    return 0;
}

int uhdr_mux_prepare_scatter(const uint8_t *primary_jpeg, size_t primary_len,
                             const uint8_t *gm_jpeg, size_t gm_len,
                             const uhdr_metadata_t *meta,
                             uhdr_mux_scratch_t *scratch,
                             uhdr_scatter_plan_t *out_plan)
{
    if (!primary_jpeg || !gm_jpeg || !meta || !scratch || !out_plan ||
        primary_len < 4u || gm_len < 4u)
        return -1;
    if (gm_jpeg[0] != 0xffu || gm_jpeg[1] != 0xd8u)
        return -1;

    size_t split_off = uhdr_mux_find_insert_offset(primary_jpeg, primary_len);
    if (!split_off || split_off > primary_len)
        return -1;

    if (build_gm_meta(meta, scratch->gm_meta, sizeof(scratch->gm_meta), &scratch->gm_meta_len) != 0)
        return -1;

    size_t decorated_gm_len = scratch->gm_meta_len + (gm_len - 2u);
    if (build_primary_meta(primary_len, split_off, decorated_gm_len,
                           scratch->primary_meta, sizeof(scratch->primary_meta),
                           &scratch->primary_meta_len) != 0)
        return -1;

    out_plan->chunks[0] = primary_jpeg;
    out_plan->lengths[0] = split_off;

    out_plan->chunks[1] = scratch->primary_meta;
    out_plan->lengths[1] = scratch->primary_meta_len;

    out_plan->chunks[2] = primary_jpeg + split_off;
    out_plan->lengths[2] = primary_len - split_off;

    out_plan->chunks[3] = scratch->gm_meta;
    out_plan->lengths[3] = scratch->gm_meta_len;

    out_plan->chunks[4] = gm_jpeg + 2u;
    out_plan->lengths[4] = gm_len - 2u;

    out_plan->num_chunks = 5u;
    out_plan->total_bytes = primary_len + scratch->primary_meta_len + decorated_gm_len;
    return 0;
}

int uhdr_mux_contiguous(const uint8_t *primary_jpeg, size_t primary_len,
                        const uint8_t *gm_jpeg, size_t gm_len,
                        const uhdr_metadata_t *meta,
                        uint8_t *out_buf, size_t out_cap, size_t *out_bytes)
{
    if (!out_buf || !out_bytes)
        return -1;
    uhdr_mux_scratch_t scratch;
    uhdr_scatter_plan_t plan;
    if (uhdr_mux_prepare_scatter(primary_jpeg, primary_len, gm_jpeg, gm_len,
                                 meta, &scratch, &plan) != 0)
        return -1;
    if (out_cap < plan.total_bytes)
        return -1;

    size_t pos = 0;
    for (size_t i = 0; i < plan.num_chunks; ++i) {
        uhdr_memcpy(out_buf + pos, plan.chunks[i], plan.lengths[i]);
        pos += plan.lengths[i];
    }
    *out_bytes = pos;
    return 0;
}
