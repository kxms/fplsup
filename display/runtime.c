#include "runtime.h"
#include "native_backend.h"
#ifdef FPL_DISPLAY_HYBRID_ZOOM_PREVIEW
#include "../zoom/hybrid_zoom.h"
#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
#include "../usb/resident/aux/aux_resident_call.h"
#endif
#endif

#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
static bool status_rotation_profile(struct fpl_preview_options options)
{
    return options.rotate180 && options.squeeze == 1;
}
#endif

static bool held_begin(void *context)
{
    (void)context;
    return true;
}

static void held_end(void *context)
{
    (void)context;
}

static bool geometry_only(const struct fpl_display_runtime *runtime)
{
    const struct fpl_preview_options options = runtime->controller.options;
    return !runtime->stopping && !runtime->restore_pending &&
           (options.squeeze != 1 || runtime->controller.tap_zoom_enabled) &&
           !options.mirror && !options.rotate180;
}

static bool restore_lcd_orientation(struct fpl_display_runtime *runtime)
{
    const uint32_t address = FPL_DISPLAY_LAYER_DIRECTIONS;
    const struct fpl_preview_reader reader = runtime->controller.reader;
    const uint32_t mask = runtime->lcd_orientation_mask;
    const uint32_t rotation = runtime->baseline_touch_rotated;
    uint32_t touch[2];
    if (runtime->lcd_touch_owned &&
        (!reader.read(reader.context, FPL_DISPLAY_TOUCH_ROTATION, touch, sizeof touch) ||
         touch[0] > 1 || touch[1] != FPL_DISPLAY_TOUCH_CLASS))
        return false;
    uint32_t layers;
    if (!reader.read(reader.context, address, &layers, sizeof layers))
        return false;
    const uint32_t baseline = runtime->baseline_layers & mask;
    if ((layers & mask) != baseline) {
        layers = (layers & ~mask) | baseline;
        if (!runtime->write(runtime->io_context, address, &layers, sizeof layers) ||
            !reader.read(reader.context, address, &layers, sizeof layers) || (layers & mask) != baseline)
            return false;
    }
    if (runtime->lcd_touch_owned && touch[0] != rotation &&
        (!runtime->write(runtime->io_context, FPL_DISPLAY_TOUCH_ROTATION, &rotation, sizeof rotation) ||
         !reader.read(reader.context, FPL_DISPLAY_TOUCH_ROTATION, touch, sizeof touch[0]) ||
         touch[0] != rotation))
        return false;
    runtime->lcd_orientation_mask = 0;
    runtime->lcd_touch_owned = false;
    runtime->restore_pending = false;
    runtime->baseline_valid = false;
    runtime->controller.active.zoom = 0;
    runtime->controller.touch_pending = false;
    return true;
}

static bool update_geometry(struct fpl_display_controller *controller, struct fpl_display_frame *frame,
                            const struct fpl_preview_input *input, uint8_t panel)
{
    if (!controller->tap_zoom_enabled) {
        if (!fpl_preview_desqueeze_frame(frame->descriptor, frame->size, input->roles.picture,
                                           controller->options.squeeze))
            return false;
        frame->geometry_action = FPL_DISPLAY_GEOMETRY_DESQUEEZE;
        return true;
    }

    struct fpl_preview *current = &controller->active;
    const struct fpl_preview_options options = controller->options;
    struct fpl_orientation_plan native;
    if (!fpl_plan_lcd_orientation(&input->route, input->roles, input->native_layers,
                                  input->native_touch_rotated, false, false, &native))
        return false;
    bool same_view = current->zoom && current->generation == input->generation &&
        current->picture_layer == input->roles.picture && current->options.squeeze == options.squeeze &&
        current->orientation.layer_mask == native.layer_mask &&
        current->orientation.layer_bits == native.layer_bits &&
        current->orientation.touch_rotated == native.touch_rotated;
    if (same_view && controller->touch_pending) {
        struct fpl_preview next;
        const unsigned zoom = current->zoom > 1 ? 1 : 2;
        if (fpl_preview_stage_tap(frame->descriptor, frame->size, current,
                                  controller->pending_touch, zoom, &next)) {
            *current = next;
            controller->touch_pending = false;
            frame->geometry_action = FPL_DISPLAY_GEOMETRY_TAP;
            return true;
        }
    }
    if (same_view && fpl_preview_refresh_frame(frame->descriptor, frame->size, input->generation, current)) {
        controller->touch_pending = false;
        frame->geometry_action = FPL_DISPLAY_GEOMETRY_REFRESH;
        return true;
    }

    struct fpl_preview next;
    if (!fpl_preview_prepare_frame(frame->descriptor, frame->size, input, panel, options, &next))
        return false;
    next.view_revision = current->view_revision + 1u;
    *current = next;
    controller->touch_pending = false;
    frame->geometry_action = FPL_DISPLAY_GEOMETRY_BASELINE;
    return true;
}

#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
bool fpl_display_runtime_zoom_target(struct fpl_display_runtime *runtime, uint16_t *target)
{
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
    const uint32_t settings = atomic_load_explicit(&runtime->shared_zoom->settings, memory_order_acquire);
    return fpl_preview_hybrid_zoom_configured_target(&runtime->controller.reader, settings, target);
#else
    return fpl_preview_hybrid_zoom_target(&runtime->controller.reader, target);
#endif
}

#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
/* Return only our own exact crop in an existing native replacement.
 * No saved address is dereferenced. A staged message is not a receipt. */
static bool exit_route(struct fpl_display_runtime *r,uint32_t dispatch,
                       struct fpl_preview_native_snapshot *s)
{
    struct fpl_layer_route route;
    uint8_t panel,out;
    return dispatch && r->crop_dispatch==dispatch && dispatch==atomic_load(&r->zoom_lcd_dispatch) &&
        r->restore_pending && !r->restored && !r->lcd_orientation_mask &&
        !r->controller.tap_zoom_enabled && r->controller.options.squeeze==1 &&
        !r->controller.options.mirror && !r->controller.options.rotate180 &&
        r->crop_ratio>FPL_HYBRID_ZOOM_ONE &&
        r->crop_ratio==(uint16_t)atomic_load(&r->hybrid_submission) &&
        !fpl_native_zoom_pending(r->shared_zoom) &&
        !fpl_preview_hybrid_zoom_restore_page(&r->controller.reader) &&
        fpl_preview_read_fp_l_frame_display(&r->controller.reader,dispatch,r->controller.cache,
                                            sizeof r->controller.cache,s) &&
        s->generation==r->crop_generation &&
        s->output_selector==1 && s->output_format==1 &&
        fpl_native_picture_layer(s->output_selector,s->output_format)==3 &&
        fpl_decode_layer_route(s->outputs,s->mode_register,s->remap,&route) &&
        fpl_panel_output(&route,&panel) && route.outputs==panel &&
        fpl_layer_output(&route,3,&out) && out==panel &&
        (fpl_display_layer_gates(s->global_control)&8u);
}
static bool exit_geometry(struct fpl_display_runtime *r,const struct fpl_picture_geometry *g,bool full)
{
    struct fpl_hybrid_zoom_window w;
    const struct fpl_picture_rect a=g->rectangles[0],b=g->rectangles[1],last=r->crop_output;
    return g->logical_layer==3 && a.frame_width==1620 && a.frame_height==1080 &&
        fpl_hybrid_zoom_window(1620,1080,r->crop_ratio,2,2,&w) &&
        (full?(!a.x&&!a.y&&a.width==1620&&a.height==1080):
           (a.x==w.x&&a.y==w.y&&a.width==w.width&&a.height==w.height)) &&
        b.frame_width==1024 && b.frame_height==682 && b.width && b.height &&
        b.x+b.width<=1024 && b.y+b.height<=682 &&
        b.x==last.x && b.y==last.y && b.width==last.width && b.height==last.height;
}
static bool exit_lock(struct fpl_display_runtime *r,struct fpl_display_native_lock *lock)
{
    if(!r->write || r->failed_release.count || r->controller.reader.context!=r->io_context)return false;
    *lock=(struct fpl_display_native_lock){.reader=r->controller.reader,.wait=r->wait,.signal=r->signal};
    if(fpl_display_native_lock_acquire(lock))return true;
    if(lock->count)r->failed_release=*lock;
    return false;
}
static bool stage_exit(struct fpl_display_runtime *r,const struct fpl_display_frame *f)
{
    struct fpl_display_native_lock lock;
    atomic_store(&r->exit_reason,1u);
    if(!exit_lock(r,&lock))return false;
    atomic_store(&r->exit_reason,2u);
    struct fpl_preview_native_snapshot s;
    struct fpl_picture_geometry g;
    bool changed=false;
    if(!r->stopping && !(atomic_load(&r->shared_zoom->lcd_sequence)&1u) &&
       exit_route(r,f->dispatch,&s)){
        atomic_store(&r->exit_reason,3u);
        /* Stock may have replaced the crop with an exact full picture
           already. Observe it unchanged. Only LCD AFTER + STOP cache checks
           can confirm restoration, just as for the staged crop path. */
        const bool decoded=fpl_preview_read_picture(f->descriptor,f->size,&g);
        if(decoded && exit_geometry(r,&g,true) && !fpl_native_zoom_pending(r->shared_zoom)){
            atomic_store(&r->exit_reason,13u);
            atomic_store(&r->exit_stage,1u);
        }else if(decoded && exit_geometry(r,&g,false)){
        const struct fpl_picture_rect o=g.rectangles[1];
        const struct fpl_view v={.source={0,0,1620,1080},.screen={o.x,o.y,o.width,o.height}};
        struct fpl_view rounded;
        if(!fpl_native_zoom_pending(r->shared_zoom) &&
           fpl_preview_stage_picture(f->descriptor,f->size,3,&v,&rounded)){
            changed=true;
            atomic_store(&r->exit_reason,4u);
            atomic_store(&r->exit_stage,1u);
        }
    }
    }
    if(!fpl_display_native_lock_release(&lock)){r->failed_release=lock;atomic_store(&r->exit_stage,0u);atomic_store(&r->exit_reason,5u);}
    return changed;
}
static bool full_lcd(const uint8_t *c)
{
    static const uint8_t full[]={0x54,6,0x38,4,0x54,6,0x38,4,0,0,0,0};
    for(unsigned i=0;i<sizeof full;i++)if(c[0x64+i]!=full[i])return false;
    return c[0x83]==3 && c[0x84]==12 && c[0x76]==0 && c[0x77]==4 &&
           c[0x78]==0xaa && c[0x79]==2;
}
/* Only the original STOP under its two native locks may retire a receipt. */
static void confirm_exit(struct fpl_display_runtime *r)
{
    struct fpl_preview_native_snapshot s;
    struct fpl_picture_geometry g;
    if(atomic_load(&r->exit_stage)==3)atomic_store(&r->exit_reason,10u);
    if(atomic_load(&r->exit_stage)==3 && !atomic_load(&r->exit_lcd_active) &&
       !(atomic_load(&r->shared_zoom->lcd_sequence)&1u) &&
       exit_route(r,r->crop_dispatch,&s)){
        atomic_store(&r->exit_reason,11u);
        if(fpl_preview_read_cached_picture(&s,3,&g) && exit_geometry(r,&g,true) &&
       !fpl_native_zoom_pending(r->shared_zoom) && atomic_load(&r->exit_stage)==3){
        r->restore_pending=false;
        r->crop_dispatch=0;
        atomic_store(&r->exit_stage,4u);
        atomic_store(&r->exit_reason,12u);
        }
    }
}
#endif

uint32_t fpl_display_runtime_lcd(struct fpl_display_runtime *runtime, uint8_t *config,
                               uint32_t origin, bool after, uint32_t status)
{
    struct fpl_native_zoom_shared *shared = runtime->shared_zoom;
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
    /* An existing driver call after leaving STILL may now carry our full window.
     * Keep the stock configuration byte-for-byte and require its own AFTER. */
    if(after && atomic_load(&runtime->exit_lcd_active)){
        if(atomic_load(&runtime->exit_lcd_active)!=(uintptr_t)config){
            atomic_store(&runtime->exit_stage,0u);
            atomic_store(&runtime->exit_reason,8u);
            return 0;
        }
        if(atomic_load(&runtime->exit_stage)==2u)
            atomic_store(&runtime->exit_stage,!status && full_lcd(config) &&
                         !fpl_native_zoom_pending(shared) ? 3u : 0u);
        atomic_store(&runtime->exit_reason,atomic_load(&runtime->exit_stage)==3u?9u:8u);
        atomic_store(&runtime->exit_lcd_active,0u);
        return 1;
    }
    if(!after && config[0x83]==3u && atomic_load(&runtime->exit_stage)){
        if(atomic_load(&runtime->exit_stage)==1u && !runtime->stopping &&
           !(atomic_load(&shared->lcd_sequence)&1u) && !fpl_native_zoom_pending(shared) &&
           full_lcd(config) && !fpl_preview_hybrid_zoom_restore_page(&runtime->controller.reader)){
            atomic_store(&runtime->exit_reason,7u);
            atomic_store(&runtime->exit_stage,2u);
            atomic_store(&runtime->exit_lcd_active,(uintptr_t)config);
            return 1;
        }
        atomic_store(&runtime->exit_reason,6u);
        atomic_store(&runtime->exit_stage,0u);
    }
    if(!after && atomic_load(&runtime->exit_lcd_active))return 0;
#endif
    if (after) {
        if (!(atomic_load_explicit(&shared->lcd_sequence, memory_order_relaxed) & 1u))
            return 0;
        shared->lcd_return = status;
        if (shared->lcd_result && status == 0u && shared->lcd_capture &&
            shared->lcd_capture == atomic_load_explicit(&shared->capture, memory_order_acquire)) {
            if (shared->lcd_first_capture != shared->lcd_capture) {
                shared->lcd_first_origin = origin;
                shared->lcd_first_before = shared->lcd_before_size;
                shared->lcd_first_after = shared->lcd_after_size;
                shared->lcd_first_capture = shared->lcd_capture;
            }
        }
        const uint32_t seq = atomic_load_explicit(&shared->lcd_sequence, memory_order_relaxed);
        atomic_store_explicit(&shared->lcd_sequence, seq + 1u, memory_order_release);
        return 1;
    }
    if (runtime->stopping || !atomic_load_explicit(&shared->armed, memory_order_acquire) ||
        !atomic_load_explicit(&runtime->zoom_profile_valid, memory_order_acquire) ||
        !fpl_preview_hybrid_zoom_restore_page(&runtime->controller.reader) ||
        config[0x83] != 3u)
        return 0;
    const uint32_t seq = atomic_load_explicit(&shared->lcd_sequence, memory_order_relaxed);
    if (seq & 1u)
        return 0;
    const uint32_t capture = atomic_load_explicit(&shared->capture, memory_order_acquire);
    const uint32_t pending = fpl_native_zoom_pending(shared);
    const uint32_t percent = pending ? (uint16_t)pending :
        atomic_load_explicit(&shared->presented, memory_order_acquire);
    if (!fpl_native_zoom_percent_valid(percent))
        return 0;
    atomic_store_explicit(&shared->lcd_sequence, seq + 1u, memory_order_release);
    shared->lcd_capture = capture;
    shared->lcd_origin = origin;
    /* These fields are aligned halfword pairs in the native driver record. */
    shared->lcd_before_size = (uint32_t)config[0x68] | (uint32_t)config[0x69] << 8 |
                             (uint32_t)config[0x6a] << 16 | (uint32_t)config[0x6b] << 24;
    shared->lcd_before_origin = (uint32_t)config[0x6c] | (uint32_t)config[0x6d] << 8 |
                               (uint32_t)config[0x6e] << 16 | (uint32_t)config[0x6f] << 24;
    shared->lcd_result = fpl_preview_crop_lcd_config(config, 0xacu, (uint16_t)percent);
    shared->lcd_after_size = (uint32_t)config[0x68] | (uint32_t)config[0x69] << 8 |
                            (uint32_t)config[0x6a] << 16 | (uint32_t)config[0x6b] << 24;
    shared->lcd_after_origin = (uint32_t)config[0x6c] | (uint32_t)config[0x6d] << 8 |
                              (uint32_t)config[0x6e] << 16 | (uint32_t)config[0x6f] << 24;
    return 1;
}

uint32_t fpl_display_runtime_restore_picture(struct fpl_display_runtime *runtime,
                                             const struct fpl_display_frame *frame)
{
    if (frame->origin != FPL_DISPLAY_NATIVE_RESTORE || !frame->dispatch || runtime->stopping)
        return 0;
    /* The stock producer is about to copy this private message. At this
     * point its output layer may still be disabled during blackout. */
    struct fpl_native_zoom_shared *shared = runtime->shared_zoom;
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
    atomic_store(&runtime->exit_reason,0u);
    atomic_store(&runtime->exit_stage,0u);
#endif
    const uint32_t count = atomic_load_explicit(&shared->native_resume_count, memory_order_relaxed);
    atomic_store_explicit(&shared->native_resume_count, count + 1u, memory_order_relaxed);

    enum fpl_native_zoom_resume_result result;
    const uint32_t ticket = fpl_native_zoom_pending(shared);
    if (!atomic_load_explicit(&shared->armed, memory_order_acquire) ||
        !atomic_load_explicit(&runtime->zoom_profile_valid, memory_order_acquire)) {
        result = FPL_ZOOM_RESUME_DISABLED;
    } else if (frame->dispatch != atomic_load_explicit(&runtime->zoom_lcd_dispatch,
                                                     memory_order_acquire)) {
        result = FPL_ZOOM_RESUME_OTHER_DISPATCH;
    } else {
        const uint32_t percent = ticket ? (uint16_t)ticket :
            fpl_preview_hybrid_zoom_restore_page(&runtime->controller.reader) ?
            atomic_load_explicit(&shared->presented, memory_order_acquire) : 0u;
        if (!fpl_native_zoom_percent_valid(percent)) {
            result = FPL_ZOOM_RESUME_NO_RATIO;
        } else if (!fpl_preview_restore_hybrid_zoom(frame->descriptor, frame->size, (uint16_t)percent)) {
            result = FPL_ZOOM_RESUME_GEOMETRY;
        } else {
            result = FPL_ZOOM_RESUME_APPLIED;
        }
    }
    atomic_store_explicit(&shared->native_resume_result, result, memory_order_relaxed);
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
    if(result==FPL_ZOOM_RESUME_NO_RATIO && !ticket && !atomic_load(&runtime->exit_lcd_active) &&
       !fpl_preview_hybrid_zoom_restore_page(&runtime->controller.reader))
        return stage_exit(runtime,frame);
#endif
    if (result != FPL_ZOOM_RESUME_APPLIED)
        return 0;
    if (ticket) {
        atomic_store_explicit(&shared->first_native_resume, ticket, memory_order_release);
        if (atomic_load_explicit(&shared->completed, memory_order_acquire) == ticket)
            fpl_native_zoom_finish_resume(shared, ticket, FPL_DISPLAY_NATIVE_RESTORE);
    }
    return 1;
}

static bool hybrid_62k_frame(struct fpl_display_runtime *runtime, struct fpl_display_frame *frame,
                             unsigned picture, uint16_t *ratio)
{
    enum { DIRECT_LIVE_PICTURE = 0xc02ec990u, MAX_RESUME_PICTURES = 180u };
    const struct fpl_preview_reader *reader = &runtime->controller.reader;
    struct fpl_native_zoom_shared *shared = runtime->shared_zoom;
    const bool available = !runtime->stopping &&
        atomic_load_explicit(&shared->armed, memory_order_acquire);
    const uint32_t ticket = available ? fpl_native_zoom_pending(shared) : 0u;
    const bool live = fpl_preview_hybrid_zoom_page(reader, false);
    const bool returning = ticket && frame->origin == DIRECT_LIVE_PICTURE &&
        fpl_preview_hybrid_zoom_page(reader, true);
    const bool eligible = available && (live || returning) &&
        atomic_load_explicit(&runtime->zoom_profile_valid, memory_order_acquire);

    uint16_t sample;
    const uint16_t percent = ticket && eligible ? (uint16_t)ticket :
        eligible && fpl_display_runtime_zoom_target(runtime, &sample) ?
        fpl_hybrid_zoom_native_percent(sample) : 0u;
    const uint16_t target = percent ? fpl_hybrid_zoom_from_percent(percent) : FPL_HYBRID_ZOOM_ONE;
    if (!fpl_preview_apply_hybrid_zoom(frame->descriptor, frame->size, picture, target, ratio)) {
        /* An exit submission can return the already cropped preview. Only
         * undo our own last window, on the same display and generation. */
        struct fpl_picture_geometry geometry;
        struct fpl_hybrid_zoom_window expected;
        unsigned reject=0u;
        if(!runtime->stopping || !runtime->restore_pending || runtime->restored)reject=1u;
        else if(picture!=3u)reject=2u;
        else if(!frame->dispatch || frame->dispatch!=runtime->crop_dispatch)reject=3u;
        else if(frame->generation!=runtime->crop_generation)reject=4u;
        else if(runtime->crop_ratio<=FPL_HYBRID_ZOOM_ONE)reject=5u;
        else if(runtime->crop_ratio!=(uint16_t)atomic_load_explicit(&runtime->hybrid_submission,memory_order_acquire))reject=6u;
        else if(fpl_native_zoom_pending(shared))reject=7u;
        else if(!fpl_preview_read_picture(frame->descriptor,frame->size,&geometry))reject=8u;
        else if(geometry.logical_layer!=picture)reject=9u;
        else if(!fpl_hybrid_zoom_window(1620,1080,runtime->crop_ratio,2,2,&expected))reject=10u;
        if(reject){if(runtime->stopping)runtime->stop_geometry_reject=reject;return false;}
        const struct fpl_picture_rect in = geometry.rectangles[0], out = geometry.rectangles[1];
        const struct fpl_picture_rect last = runtime->crop_output;
        if (in.frame_width != 1620 || in.frame_height != 1080 ||
            in.x != expected.x || in.y != expected.y ||
            in.width != expected.width || in.height != expected.height ||
            out.frame_width != 1024 || out.frame_height != 682 ||
            out.x != last.x || out.y != last.y || out.width != last.width || out.height != last.height){
            runtime->stop_geometry_reject=
                (in.frame_width!=1620 || in.frame_height!=1080 || in.x!=expected.x || in.y!=expected.y ||
                 in.width!=expected.width || in.height!=expected.height)?11u:12u;
            return false;
        }
        const struct fpl_view full = {.source={0,0,1620,1080},
                                      .screen={out.x,out.y,out.width,out.height}};
        struct fpl_view rounded;
        if (!fpl_preview_stage_picture(frame->descriptor, frame->size, picture, &full, &rounded)){
            runtime->stop_geometry_reject=13u;return false;
        }
        *ratio = FPL_HYBRID_ZOOM_ONE;
    }
    runtime->crop_dispatch = 0;
    if (!runtime->stopping && *ratio > FPL_HYBRID_ZOOM_ONE && picture == 3u) {
        struct fpl_picture_geometry saved;
        if (fpl_preview_read_picture(frame->descriptor, frame->size, &saved)) {
            runtime->crop_output = saved.rectangles[1];
            runtime->crop_generation = frame->generation;
            runtime->crop_ratio = *ratio;
            runtime->crop_dispatch = frame->dispatch;
        }
    }

    if (*ratio == target && (live || returning))
        atomic_store_explicit(&shared->presented, percent, memory_order_release);
    if (!ticket || !eligible || *ratio != target)
        return true;

    if (runtime->zoom_frame_ticket != ticket) {
        runtime->zoom_frame_ticket = ticket;
        runtime->zoom_frames_waited = 0;
    }
    const bool complete = atomic_load_explicit(&shared->completed, memory_order_acquire) == ticket;
    const bool restored = atomic_load_explicit(&shared->first_native_resume,
                                               memory_order_acquire) == ticket;
    /* A GUI-induced cached picture can arrive during blackout. It can inherit
     * the ratio but cannot acknowledge the native restore. */
    if ((complete && restored) || ++runtime->zoom_frames_waited == MAX_RESUME_PICTURES)
        fpl_native_zoom_finish_resume(shared, ticket, restored ? FPL_DISPLAY_NATIVE_RESTORE : 0u);
    return true;
}
#endif

static uint32_t dispatch_locked(struct fpl_display_runtime *runtime, unsigned event, void *data)
{
    if (event == FPL_DISPLAY_STOP) {
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
        if(!runtime->stopping && runtime->shared_zoom)confirm_exit(runtime);
#endif
        runtime->stopping = true;
        runtime->controller.touch_pending = false;
#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
        if (runtime->lcd_orientation_mask == 0x303000u &&
            status_rotation_profile(runtime->controller.options))
            return 1;
#endif
        if (runtime->lcd_orientation_mask)
            (void)restore_lcd_orientation(runtime);
        runtime->restored = !runtime->restore_pending;
        return 1;
    }
    if (runtime->stopping && (event != FPL_DISPLAY_FRAME || runtime->restored))
        return 0;
    if (runtime->stopping) {
        if (runtime->lcd_orientation_mask) {
            runtime->restored = restore_lcd_orientation(runtime);
            return 0; /* The original picture follows the restored register. */
        }
        runtime->controller.options = (struct fpl_preview_options){1, false, false};
        runtime->controller.tap_zoom_enabled = false;
    }
    struct fpl_preview_native_snapshot snapshot;
    uint32_t lcd_mask = 0;
    struct fpl_display_native_backend native = {
        .context = runtime->io_context,
        .begin = held_begin, .end = held_end,
        .read = runtime->controller.reader.read, .write = runtime->write,
    };
    /* Reader and writer use the same bounded I/O context. */
    if (event == FPL_DISPLAY_FRAME) {
        struct fpl_display_frame *frame = data;
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
        if(!runtime->stopping)atomic_store(&runtime->exit_stage,0u);
#endif
        struct fpl_layer_route route;
        frame->stage = FPL_DISPLAY_FRAME_SNAPSHOT;
        if (!fpl_preview_read_fp_l_frame_display(&runtime->controller.reader, frame->dispatch,
                                                 runtime->controller.cache,
                                                 sizeof runtime->controller.cache, &snapshot))
            return 0;
        frame->stage = FPL_DISPLAY_FRAME_ROUTE;
        const unsigned picture = fpl_native_picture_layer(snapshot.output_selector, snapshot.output_format);
        if (!fpl_decode_layer_route(snapshot.outputs, snapshot.mode_register, snapshot.remap, &route) ||
            !fpl_resolve_layer(&route, picture, &native.hardware_layer))
            return 0;
        frame->generation = snapshot.generation;
#ifdef FPL_DISPLAY_HYBRID_ZOOM_PREVIEW
        /* A newly selected display preset can be neutral while the previous
         * preset still owns LCD and touch rotation. Let the normal restore
         * path release them before zoom can consume a frame. */
        if (!runtime->lcd_orientation_mask && !runtime->controller.tap_zoom_enabled &&
            runtime->controller.options.squeeze == 1 &&
            !runtime->controller.options.mirror && !runtime->controller.options.rotate180) {
            uint8_t panel, output;
            frame->stage = FPL_DISPLAY_FRAME_UPDATE;
            uint16_t ratio;
            if (!fpl_panel_output(&route, &panel) || route.outputs != panel ||
                !fpl_layer_output(&route, picture, &output) || output != panel ||
                !(fpl_display_layer_gates(snapshot.global_control) & (1u << picture)) ||
#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
                !hybrid_62k_frame(runtime, frame, picture, &ratio))
#else
                !fpl_preview_hybrid_zoom_frame(&runtime->controller.reader, frame->descriptor,
                    frame->size, picture, runtime->stopping, &ratio))
#endif
                return 0;
            frame->output_selector = snapshot.output_selector;
            frame->output_format = snapshot.output_format;
            frame->layer_masks = ratio;
            frame->geometry_action = FPL_DISPLAY_GEOMETRY_HYBRID_ZOOM;
#if defined(FPL_DISPLAY_HYBRID_ZOOM_REFRESH) || defined(FPL_DISPLAY_HYBRID_ZOOM_EVENT)
            const uint32_t previous =
                atomic_load_explicit(&runtime->hybrid_submission, memory_order_relaxed);
            const uint32_t next = ((previous + 0x10000u) & 0xffff0000u) | ratio;
            atomic_store_explicit(&runtime->hybrid_submission, next, memory_order_release);
#endif
            runtime->restore_pending = ratio > FPL_HYBRID_ZOOM_ONE;
            if (runtime->stopping)
                runtime->restored = true;
            if (!runtime->restore_pending)
                return 0; /* The original dispatcher submits the fresh stock picture. */
            frame->result = FPL_PREVIEW_COMMITTED;
            return 1;
        }
#endif
        if (geometry_only(runtime)) {
            uint8_t panel, output;
            frame->stage = FPL_DISPLAY_FRAME_UPDATE;
            if (!fpl_panel_output(&route, &panel) || !fpl_layer_output(&route, picture, &output) ||
                output != panel || !(fpl_display_layer_gates(snapshot.global_control) & (1u << picture)))
                return 0;
            const struct fpl_preview_input input = {
                .route = route, .roles = {.picture = picture, .active_mask = 1u << picture},
                .native_layers = snapshot.native_layers, .generation = snapshot.generation,
                .native_touch_rotated = snapshot.native_touch_rotated,
            };
            if (!update_geometry(&runtime->controller, frame, &input, panel))
                return 0;
            struct fpl_picture_geometry previous;
            if (fpl_preview_read_cached_picture(&snapshot, picture, &previous)) {
                const struct fpl_picture_rect crop = previous.rectangles[0];
                frame->cached_crop = crop.width | (uint32_t)crop.height << 16;
            }
            frame->output_selector = snapshot.output_selector;
            frame->output_format = snapshot.output_format;
            frame->result = FPL_PREVIEW_COMMITTED;
            return 1;
        }
        native.descriptor = frame->descriptor;
        native.descriptor_size = frame->size;
        native.generation = snapshot.generation;
        const struct fpl_preview_options options = runtime->controller.options;
        uint8_t panel;
        const bool lcd_only = fpl_panel_output(&route, &panel) && route.outputs == panel;
        if (lcd_only && (options.mirror || options.rotate180) &&
            (!runtime->restore_pending || runtime->lcd_orientation_mask)) {
            snapshot.lcd_handoff_layers = fpl_preview_lcd_handoff_layers(&snapshot, picture,
                                                                         options.rotate180);
#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
            if (picture == 3 && (snapshot.lcd_handoff_layers & 0x28u) == 0x28u &&
                status_rotation_profile(options) && fpl_display_status_origin_ready())
                snapshot.lcd_handoff_layers &= 0x28u;
#endif
            if (runtime->flip_mask)
                lcd_mask = runtime->flip_mask(snapshot.lcd_handoff_layers, options.rotate180);
#ifndef FPL_EXTERNAL_FEATURES
            else for (unsigned layer = 0; layer < 6; ++layer) {
                if (snapshot.lcd_handoff_layers & (1u << layer))
                    lcd_mask |= (options.rotate180 ? 3u : 1u) << (4 * layer);
            }
#endif
        }
        if (runtime->lcd_orientation_mask &&
            (lcd_mask != runtime->lcd_orientation_mask ||
             snapshot.generation != runtime->baseline_generation)) {
            if (restore_lcd_orientation(runtime))
                frame->result = FPL_PREVIEW_RESTORED;
            return 0; /* Let the original picture use the restored registers. */
        }
        if (!runtime->baseline_valid || runtime->baseline_generation != snapshot.generation) {
            runtime->baseline_layers = snapshot.native_layers;
            runtime->baseline_touch_rotated = snapshot.native_touch_rotated;
            runtime->baseline_generation = snapshot.generation;
            runtime->baseline_valid = true;
        }
        if (lcd_mask) {
            snapshot.native_layers = (snapshot.native_layers & ~lcd_mask) |
                                     (runtime->baseline_layers & lcd_mask);
            if (options.rotate180)
                snapshot.native_touch_rotated = runtime->baseline_touch_rotated;
        } else {
            snapshot.native_layers = runtime->baseline_layers;
            snapshot.native_touch_rotated = runtime->baseline_touch_rotated;
        }
        frame->stage = FPL_DISPLAY_FRAME_UPDATE;
    }
    fpl_display_native_backend_bind(&native, &runtime->controller.backend);
    uint32_t result;
    if (event == FPL_DISPLAY_SETTINGS) {
        const struct fpl_display_settings *settings = data;
        result = fpl_display_controller_configure(&runtime->controller, settings->options,
                                                  settings->tap_zoom_enabled);
    } else if (event == FPL_DISPLAY_FRAME) {
        struct fpl_display_frame *frame = data;
        result = fpl_display_controller_apply_frame(&runtime->controller, frame, &snapshot);
        if (frame->result == FPL_PREVIEW_UNAVAILABLE) {
            struct fpl_preview_layer_snapshot layers = {
                .output_selector = snapshot.output_selector,
                .output_format = snapshot.output_format,
            };
            const bool cache_valid = fpl_preview_read_layer_cache(snapshot.layer_cache,
                                                     snapshot.layer_cache_size, &layers);
            frame->output_selector = snapshot.output_selector;
            frame->output_format = snapshot.output_format;
            frame->layer_masks = layers.submitted_mask |
                (uint32_t)layers.overlay_requests << 6 |
                (uint32_t)fpl_enabled_hardware_layers(snapshot.controls) << 8 |
                (uint32_t)fpl_display_layer_gates(snapshot.global_control) << 16 |
                (uint32_t)cache_valid << 24;
        }
    } else {
        result = fpl_display_controller_dispatch(&runtime->controller, event, data);
    }
    runtime->controller.backend = (struct fpl_preview_backend){0};
    if (event == FPL_DISPLAY_FRAME) {
        enum fpl_preview_commit_result frame_result = ((struct fpl_display_frame *)data)->result;
        if (runtime->stopping && frame_result == FPL_PREVIEW_COMMITTED) {
            runtime->restore_pending = false;
            runtime->restored = true;
        } else if (frame_result == FPL_PREVIEW_COMMITTED || frame_result == FPL_PREVIEW_UNKNOWN) {
            const struct fpl_preview_options options = runtime->controller.options;
            runtime->restore_pending = frame_result == FPL_PREVIEW_UNKNOWN ||
                options.squeeze != 1 || options.mirror || options.rotate180 ||
                runtime->controller.tap_zoom_enabled;
            if (lcd_mask) {
                runtime->lcd_orientation_mask = lcd_mask;
                runtime->lcd_touch_owned = runtime->controller.options.rotate180;
            }
        }
    }
    return result;
}

uint32_t fpl_display_runtime_dispatch(void *context, unsigned event, void *data)
{
    struct fpl_display_runtime *runtime = context;
    if (!runtime || !data || !runtime->write || runtime->failed_release.count ||
        runtime->controller.reader.context != runtime->io_context ||
        (event != FPL_DISPLAY_FRAME && event != FPL_DISPLAY_TOUCH &&
         event != FPL_DISPLAY_SETTINGS && event != FPL_DISPLAY_STOP))
        return 0;
    if (event == FPL_DISPLAY_FRAME) {
        struct fpl_display_frame *frame = data;
        frame->result = FPL_PREVIEW_UNAVAILABLE;
        frame->stage = FPL_DISPLAY_FRAME_LOCK;
    }

    struct fpl_display_native_lock lock = {
        .reader = runtime->controller.reader, .wait = runtime->wait, .signal = runtime->signal,
    };
    if (!fpl_display_native_lock_acquire(&lock)) {
        if (lock.count)
            runtime->failed_release = lock;
        return 0;
    }
    const uint32_t result = dispatch_locked(runtime, event, data);
    if (!fpl_display_native_lock_release(&lock))
        runtime->failed_release = lock;
    return result;
}

bool fpl_display_runtime_open(struct fpl_display_observer *observer,
                              struct fpl_display_runtime *runtime)
{
    return runtime && !runtime->stopping && !runtime->failed_release.count &&
           fpl_display_observer_open(observer, runtime, fpl_display_runtime_dispatch, runtime);
}

bool fpl_display_runtime_stop(struct fpl_display_observer *observer,
                              struct fpl_display_runtime *runtime)
{
    if (!observer || !runtime || runtime->failed_release.count)
        return false;
    if (!observer->owner)
        return runtime->restored;
    if (observer->owner != runtime)
        return false;
    if (!runtime->stopping &&
        !fpl_display_runtime_dispatch(runtime, FPL_DISPLAY_STOP, runtime))
        return false;
    return runtime->restored && fpl_display_observer_close(observer, runtime);
}
