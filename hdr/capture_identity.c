#include "capture_identity.h"

uint32_t fpl_hdr_frame_at_scope(uint32_t return_site, uint32_t source_descriptor)
{
    return fpl_hdr_scope_frame_address(return_site, source_descriptor);
}

uint32_t fpl_hdr_frame_at_jpeg_writer(uint32_t return_site, uint32_t filename)
{
    if (return_site != 0xc037f1e8u || filename < 0x1000u || (filename & 3u))
        return 0;
    return filename - 0x1000u;
}

bool fpl_hdr_jpeg_segment_matches(uint32_t jpeg, uint32_t bytes, uint32_t segment, uint32_t length)
{
    if (!jpeg || bytes <= 2u || bytes > UINT32_MAX - jpeg)
        return false;
    /* The native JPEG wrapper writes the SOI itself. The remaining main
     * JPEG payload is registered with the pointer and length advanced by 2. */
    return segment == jpeg + 2u && length == bytes - 2u;
}
