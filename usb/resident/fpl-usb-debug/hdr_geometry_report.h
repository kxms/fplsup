#ifndef FPL_HDR_GEOMETRY_REPORT_H
#define FPL_HDR_GEOMETRY_REPORT_H

#include <stdatomic.h>
#include <stdint.h>

#define FPL_HDR_GEOMETRY_MAGIC 0x314f4547u /* GEO1 */
#define FPL_HDR_GEOMETRY_VERSION 4u
#define FPL_HDR_GEOMETRY_ABI 8u
#define FPL_HDR_GEOMETRY_OBSERVERS 5u
#define FPL_HDR_PHOTO_WINDOW_ABI 9u
#define FPL_HDR_PHOTO_WINDOW_OBSERVERS 6u
#ifdef FPL_RESIDENT_PHOTO_ZOOM
#define FPL_HDR_RESIDENT_ABI FPL_HDR_PHOTO_WINDOW_ABI
#define FPL_HDR_RESIDENT_OBSERVERS FPL_HDR_PHOTO_WINDOW_OBSERVERS
#else
#define FPL_HDR_RESIDENT_ABI FPL_HDR_GEOMETRY_ABI
#define FPL_HDR_RESIDENT_OBSERVERS FPL_HDR_GEOMETRY_OBSERVERS
#endif
#define FPL_HDR_GEOMETRY_REPORT_WORDS 67u
#define FPL_HDR_GEOMETRY_WINDOW_OFFSET 680u
#define FPL_HDR_PHOTO_ZOOM_WINDOW_OFFSET \
    (FPL_HDR_GEOMETRY_WINDOW_OFFSET + (4u + FPL_HDR_GEOMETRY_REPORT_WORDS) * 4u)

enum fpl_hdr_geometry_stage {
    FPL_GEOMETRY_BEGIN, FPL_GEOMETRY_A, FPL_GEOMETRY_B,
    FPL_GEOMETRY_BAYER, FPL_GEOMETRY_GAIN, FPL_GEOMETRY_WRITE,
    FPL_GEOMETRY_STAGE_COUNT
};

enum fpl_hdr_geometry_phase {
    FPL_GEOMETRY_NOT_READY, FPL_GEOMETRY_READY, FPL_GEOMETRY_SAVED
};

struct fpl_hdr_geometry_report {
    uint32_t magic, version;
    _Atomic uint32_t phase;
    uint32_t frame, context, task;
    uint32_t factory_quality;
    uint32_t raw_id, jpeg_id, file_number;
    uint32_t jpeg_w, jpeg_h, map_w, map_h;
    uint32_t crop[4];
    uint32_t sequence[FPL_GEOMETRY_STAGE_COUNT];
    uint32_t request[2], bank[2];
    uint32_t table_a[11], table_b[13];
    uint32_t alignment_status, alignment_us, raw_width, raw_height;
    uint32_t jpeg_quality, jpeg_target_bytes;
    uint32_t source_crop[4], source_percent, source_rows, source_sequence, source_read;
    _Atomic uint32_t publication_sequence;
};
_Static_assert(sizeof(struct fpl_hdr_geometry_report) == FPL_HDR_GEOMETRY_REPORT_WORDS * 4u,
               "Unexpected geometry diagnostic layout");

#endif
