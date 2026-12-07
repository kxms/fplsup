#ifndef UHDR_MUX_H
#define UHDR_MUX_H

#include "uhdr_gainmap.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum sizes of injected metadata blocks */
#define UHDR_MUX_MAX_PRIMARY_META 2048u
#define UHDR_MUX_MAX_GM_META      1024u

typedef struct {
    const uint8_t *chunks[5];
    size_t lengths[5];
    size_t num_chunks;
    size_t total_bytes;
} uhdr_scatter_plan_t;

typedef struct {
    uint8_t primary_meta[UHDR_MUX_MAX_PRIMARY_META];
    size_t primary_meta_len;
    uint8_t gm_meta[UHDR_MUX_MAX_GM_META];
    size_t gm_meta_len;
} uhdr_mux_scratch_t;

/* Find offset in primary JPEG after SOI (+ initial APP0/APP1 EXIF if present)
 * where Ultra HDR metadata should be spliced. Returns 0 on invalid JPEG. */
size_t uhdr_mux_find_insert_offset(const uint8_t *primary_jpeg, size_t primary_len);

/* Build primary_meta and gm_meta blocks directly when the primary JPEG is already
 * split across multiple scatter-gather nodes (e.g. EXIF header node + body node). */
int uhdr_mux_build_meta_blocks(size_t primary_total_len, size_t split_off,
                               size_t raw_gm_len, const uhdr_metadata_t *meta,
                               uhdr_mux_scratch_t *scratch);

/* Prepare zero-copy scatter-gather chunks for streaming writers (e.g., camera writer hook):
 *   chunk[0] = primary_jpeg[0 .. split_off]
 *   chunk[1] = scratch->primary_meta (XMP GContainer + ISO 21496-1 + MPF)
 *   chunk[2] = primary_jpeg[split_off .. primary_len]
 *   chunk[3] = gm_jpeg[0 .. 2] (SOI) + scratch->gm_meta (XMP hdrgm + ISO 21496-1)
 *   chunk[4] = gm_jpeg[2 .. gm_len]
 * Note: To fit in <= 5 chunks cleanly, scratch->gm_meta starts with SOI (0xFF, 0xD8),
 * so chunk[3] is scratch->gm_meta (with SOI prepended) and chunk[4] is gm_jpeg[2..gm_len]!
 * Total = 5 chunks!
 * Returns 0 on success, -1 on invalid inputs. */
int uhdr_mux_prepare_scatter(const uint8_t *primary_jpeg, size_t primary_len,
                             const uint8_t *gm_jpeg, size_t gm_len,
                             const uhdr_metadata_t *meta,
                             uhdr_mux_scratch_t *scratch,
                             uhdr_scatter_plan_t *out_plan);

/* Convenience contiguous muxer for host/offline usage. Returns 0 on success, -1 on error. */
int uhdr_mux_contiguous(const uint8_t *primary_jpeg, size_t primary_len,
                        const uint8_t *gm_jpeg, size_t gm_len,
                        const uhdr_metadata_t *meta,
                        uint8_t *out_buf, size_t out_cap, size_t *out_bytes);

#ifdef __cplusplus
}
#endif

#endif
