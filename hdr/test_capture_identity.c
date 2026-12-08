#include "capture_identity.h"

#include <assert.h>
#include <stdio.h>

int main(void)
{
    /* Frame and main JPEG payload from the archived SDIM4438 write. */
    const uint32_t frame = 0xc3522c4cu;
    const uint32_t jpeg = 0x67600680u;
    const uint32_t jpeg_bytes = 4641313u;
    const uint32_t direct_scope_returns[] = {
        0xc037c500u, 0xc037c530u, 0xc037c664u, 0xc037ce1cu, 0xc037d1d0u,
    };
    for (unsigned i = 0; i < sizeof direct_scope_returns / sizeof direct_scope_returns[0]; ++i)
        assert(fpl_hdr_frame_at_scope(direct_scope_returns[i], frame + 0x10u) == frame);

    /* 0xc037bf10 passes a copied stack descriptor rather than the frame. */
    assert(!fpl_hdr_frame_at_scope(0xc037bf10u, frame + 0x10u));
    assert(!fpl_hdr_frame_at_scope(0xc037c500u, frame + 0x11u));
    assert(!fpl_hdr_frame_at_scope(0xc037c530u, 4));
    assert(fpl_hdr_frame_at_jpeg_writer(0xc037f1e8u, frame + 0x1000u) == frame);
    assert(!fpl_hdr_frame_at_jpeg_writer(0xc037ed88u, frame + 0x1030u));
    assert(!fpl_hdr_frame_at_jpeg_writer(0xc037f1e8u, 4));

    assert(fpl_hdr_jpeg_segment_matches(jpeg, jpeg_bytes, jpeg + 2u, jpeg_bytes - 2u));
    /* A subsequent frame can reuse the buffer with a different JPEG length. */
    assert(!fpl_hdr_jpeg_segment_matches(jpeg, jpeg_bytes, jpeg + 2u, 7396542u));
    assert(!fpl_hdr_jpeg_segment_matches(jpeg, jpeg_bytes, jpeg, jpeg_bytes));
    assert(!fpl_hdr_jpeg_segment_matches(UINT32_MAX - 1u, 8u, 0u, 6u));
    assert(!fpl_hdr_jpeg_segment_matches(jpeg, 2u, jpeg + 2u, 0u));
    puts("Capture identity: verified call sites and exact main JPEG payload passed");
    return 0;
}
