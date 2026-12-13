#ifndef FPL_HDR_CAPTURE_IDENTITY_H
#define FPL_HDR_CAPTURE_IDENTITY_H

#include <stdbool.h>
#include <stdint.h>

/* These fp L 3.02 callers hand the existing observer frame-owned objects. */
static inline __attribute__((always_inline))
uint32_t fpl_hdr_scope_frame_address(uint32_t return_site, uint32_t source_descriptor)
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

uint32_t fpl_hdr_frame_at_scope(uint32_t return_site, uint32_t source_descriptor);
uint32_t fpl_hdr_frame_at_jpeg_writer(uint32_t return_site, uint32_t filename);
bool fpl_hdr_jpeg_segment_matches(uint32_t jpeg, uint32_t bytes, uint32_t segment, uint32_t length);

#endif
