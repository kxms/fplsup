#include "photo_capture_plan.h"
#include "still_output.h"

static bool same_geometry(const struct fpl_hdr_capture_geometry *a,
                           const struct fpl_hdr_capture_geometry *b)
{
    return a->raw_width == b->raw_width && a->raw_height == b->raw_height &&
           a->source_x == b->source_x && a->source_y == b->source_y &&
           a->source_width == b->source_width && a->source_height == b->source_height &&
           a->yuv_width == b->yuv_width && a->yuv_height == b->yuv_height &&
           a->jpeg_x == b->jpeg_x && a->jpeg_y == b->jpeg_y &&
           a->jpeg_width == b->jpeg_width && a->jpeg_height == b->jpeg_height &&
           a->crop_percent == b->crop_percent;
}

static bool same_selection(const struct fpl_photo_selection *a,
                            const struct fpl_photo_selection *b)
{
    return a->width == b->width && a->height == b->height &&
           a->zoom_percent == b->zoom_percent && a->mode == b->mode &&
           a->hdr_quality == b->hdr_quality && a->strength == b->strength;
}

static bool valid_route(const struct fpl_photo_selection *s, uint32_t factory)
{
    if (!s || s->zoom_percent < 100u || s->zoom_percent > 300u ||
        (unsigned)s->hdr_quality >= FPL_HDR_JPEG_QUALITY_COUNT ||
        (unsigned)s->strength >= FPL_HDR_STRENGTH_COUNT)
        return false;
    switch (s->mode) {
    case FPL_HDR_CAPTURE_JPEG: return factory == 2u;
    case FPL_HDR_CAPTURE_WITH_DNG: return factory == 0u;
    case FPL_HDR_CAPTURE_STOCK: return factory >= 2u && factory <= 4u;
    default: return false;
    }
}

bool fpl_photo_capture_begin(struct fpl_photo_capture_plan *out, uint64_t exposure,
                             const struct fpl_photo_selection *s, uint32_t factory)
{
    if (!out || !exposure || !valid_route(s, factory) || !fpl_hdr_still_size(s->width, s->height))
        return false;
    const bool hdr = s->mode != FPL_HDR_CAPTURE_STOCK;
    const bool dng = s->mode == FPL_HDR_CAPTURE_WITH_DNG;
    if (out->stage != FPL_PHOTO_PLAN_EMPTY)
        return out->stage >= FPL_PHOTO_PLAN_SELECTED && out->stage <= FPL_PHOTO_PLAN_ENCODED &&
               out->exposure == exposure && out->factory_quality == factory &&
               same_selection(&out->selection, s);

    struct fpl_photo_capture_plan p = {0};
    p.exposure = exposure;
    p.selection = *s;
    p.factory_quality = factory;
    p.jpeg_quality = hdr ? s->hdr_quality : (enum fpl_hdr_jpeg_quality)(factory - 2u);
    p.jpeg_budget_divisor = fpl_hdr_jpeg_divisor(p.jpeg_quality);
    p.write_jpeg = true;
    p.write_dng = dng;
    p.build_gainmap = hdr;
    if (hdr)
        fpl_hdr_still_map_size(s->width, s->height, &p.map_width, &p.map_height);
    p.stage = FPL_PHOTO_PLAN_SELECTED;
    *out = p;
    return true;
}

bool fpl_photo_capture_resolved(struct fpl_photo_capture_plan *p, uint64_t exposure,
                                const struct fpl_hdr_capture_geometry *g)
{
    if (!p || exposure != p->exposure || !fpl_hdr_capture_geometry_valid(g) ||
        g->yuv_width != p->selection.width || g->yuv_height != p->selection.height ||
        g->crop_percent != p->selection.zoom_percent)
        return false;
    if (p->stage == FPL_PHOTO_PLAN_GEOMETRY || p->stage == FPL_PHOTO_PLAN_ENCODED)
        return same_geometry(&p->geometry, g);
    if (p->stage != FPL_PHOTO_PLAN_SELECTED)
        return false;
    p->geometry = *g;
    p->stage = FPL_PHOTO_PLAN_GEOMETRY;
    return true;
}

bool fpl_photo_capture_encoded(struct fpl_photo_capture_plan *p, uint64_t exposure,
                               uint32_t yw, uint32_t yh,
                               uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               enum fpl_hdr_jpeg_quality quality)
{
    if (!p || (p->stage != FPL_PHOTO_PLAN_GEOMETRY && p->stage != FPL_PHOTO_PLAN_ENCODED) ||
        exposure != p->exposure ||
        quality != p->jpeg_quality)
        return false;
    struct fpl_hdr_capture_geometry g = p->geometry;
    struct fpl_hdr_output output;
    if (!fpl_hdr_plan_output(&output, yw, yh, x, y, w, h) ||
        !fpl_hdr_capture_geometry_encoder(&g, yw, yh, x, y, w, h))
        return false;
    if (p->stage == FPL_PHOTO_PLAN_ENCODED)
        return same_geometry(&p->geometry, &g);
    if (p->build_gainmap) {
        p->map_width = output.map_w;
        p->map_height = output.map_h;
    }
    p->geometry = g;
    p->stage = FPL_PHOTO_PLAN_ENCODED;
    return true;
}

bool fpl_photo_flow_select(struct fpl_photo_capture_flow *f, uint64_t exposure,
                           uint32_t ticket, const struct fpl_photo_selection *s, uint32_t factory)
{
    if (!f || !s || !exposure || !ticket || (uint16_t)ticket != s->zoom_percent ||
        s->width || s->height)
        return false;
    if (!valid_route(s, factory))
        return false; /* The Bayer job will supply the actual dimensions. */
    if (f->exposure && !f->finished)
        return f->exposure == exposure && f->ticket == ticket && f->factory_quality == factory &&
               same_selection(&f->selection, s);
    *f = (struct fpl_photo_capture_flow){
        .selection = *s, .exposure = exposure, .ticket = ticket, .factory_quality = factory,
        .effective_quality = s->mode == FPL_HDR_CAPTURE_STOCK ?
            (enum fpl_hdr_jpeg_quality)(factory - 2u) : FPL_HDR_JPEG_FINE,
    };
    return true;
}

static bool same_identity(const struct fpl_photo_owner_identity *a,
                           const struct fpl_photo_owner_identity *b)
{
    return a && b && a->frame_token && a->registry_token && a->raw_token &&
           a->frame_token == b->frame_token && a->registry_token == b->registry_token &&
           a->raw_token == b->raw_token && a->factory_quality == b->factory_quality;
}

bool fpl_photo_processing_identity_matches(const struct fpl_photo_owner_identity *a,
                                            const struct fpl_photo_owner_identity *b,
                                            uint32_t processing_task)
{
    return processing_task && same_identity(a, b);
}

bool fpl_photo_owner_matches(const struct fpl_photo_owner_identity *a,
                             const struct fpl_photo_owner_identity *b,
                             uint32_t manager, uint32_t first, uint32_t second)
{
    return manager && same_identity(a, b) &&
           (manager == first || manager == second);
}

static bool active_flow(const struct fpl_photo_capture_flow *f, uint64_t exposure)
{
    return f && exposure && f->exposure == exposure && !f->finished;
}

bool fpl_photo_flow_process(struct fpl_photo_capture_flow *f, uint64_t exposure)
{
    if (!active_flow(f, exposure))
        return false;
    f->processing = true;
    return true;
}

bool fpl_photo_flow_bayer(struct fpl_photo_capture_flow *f, uint64_t exposure,
                          uint32_t width, uint32_t height)
{
    if (!active_flow(f, exposure) || !f->processing)
        return false;
    struct fpl_photo_selection s = f->selection;
    s.width = width;
    s.height = height;
    if (!fpl_photo_capture_begin(&f->plan, exposure, &s, f->factory_quality))
        return false;
    f->bayer = true;
    return true;
}

bool fpl_photo_flow_bind_encoder(struct fpl_photo_capture_flow *f, uint64_t exposure,
                                  const struct fpl_photo_owner_identity *expected,
                                  const struct fpl_photo_owner_identity *current,
                                  uint32_t manager, uint32_t first, uint32_t second,
                                  uint32_t task, uint32_t width, uint32_t height)
{
    if (!active_flow(f, exposure) || !f->bayer || !task ||
        !fpl_photo_owner_matches(expected, current, manager, first, second) ||
        expected->factory_quality != f->factory_quality ||
        width != f->plan.selection.width || height != f->plan.selection.height ||
        (f->encoder_task && f->encoder_task != task) ||
        (f->encoder_manager && f->encoder_manager != manager))
        return false;
    f->encoder_task = task;
    f->encoder_manager = manager;
    return true;
}

bool fpl_photo_flow_resolved(struct fpl_photo_capture_flow *f, uint64_t exposure,
                             const struct fpl_hdr_capture_geometry *g)
{
    return active_flow(f, exposure) && f->bayer &&
           fpl_photo_capture_resolved(&f->plan, exposure, g);
}

bool fpl_photo_flow_quality_verified(struct fpl_photo_capture_flow *f, uint64_t exposure,
                                     enum fpl_hdr_jpeg_quality quality)
{
    if (!active_flow(f, exposure) || !f->bayer || f->native_encoded ||
        (unsigned)quality >= FPL_HDR_JPEG_QUALITY_COUNT || quality != f->plan.jpeg_quality)
        return false;
    f->effective_quality = quality;
    return true;
}

bool fpl_photo_flow_encoded(struct fpl_photo_capture_flow *f, uint64_t exposure,
                            uint32_t yw, uint32_t yh, uint32_t x, uint32_t y,
                            uint32_t width, uint32_t height)
{
    if (!active_flow(f, exposure) || !f->bayer ||
        yw != f->plan.selection.width || yh != f->plan.selection.height)
        return false;
    const bool accepted = fpl_photo_capture_encoded(&f->plan, exposure, yw, yh, x, y,
                                                    width, height, f->effective_quality);
    f->native_encoded = true;
    f->hdr_fallback |= f->plan.build_gainmap && !accepted;
    return accepted;
}

bool fpl_photo_flow_finish(struct fpl_photo_capture_flow *f, uint64_t exposure, bool hdr_muxed)
{
    if (!active_flow(f, exposure) ||
        (hdr_muxed && (!f->native_encoded || !f->plan.build_gainmap ||
                       f->plan.stage != FPL_PHOTO_PLAN_ENCODED)))
        return false;
    f->hdr_fallback |= f->plan.build_gainmap && !hdr_muxed;
    f->finished = true;
    return true;
}
