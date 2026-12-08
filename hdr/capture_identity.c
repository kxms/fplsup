#include "capture_identity.h"

uint32_t fpl_hdr_frame_at_scope(uint32_t return_site, uint32_t source_descriptor)
{
    switch (return_site) {
    case 0xc037c500u:
    case 0xc037c530u:
    case 0xc037c664u:
    case 0xc037ce1cu:
    case 0xc037d1d0u:
        if (source_descriptor >= 0x10u && !(source_descriptor & 3u))
            return source_descriptor - 0x10u;
    }
    return 0;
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
