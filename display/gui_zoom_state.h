#ifndef GUI_ZOOM_STATE_H
#define GUI_ZOOM_STATE_H
#include <stdbool.h>
#include <stdint.h>
/* State belongs to the menu owner. No subscription, deferred function or clock. */
struct gui_zoom_value {
    uint32_t focal, wide, tele, focus, settings, page, contact, profile, capture_ready;
};
struct gui_zoom_state {
    struct gui_zoom_value last;
    bool seen, busy, closing, menu_pending;
};
enum gui_zoom_work { GUI_SKIP, GUI_UPDATE, GUI_FOCUS, GUI_CLOSE };
/* A single owner event after quality-page initialization. No timer or
 * subscription. Consume only with stable inputs and never after shutdown. */
static inline void gui_zoom_ready(struct gui_zoom_state *s)
{
    if (!s->closing) s->menu_pending=true;
}
static inline bool gui_same(struct gui_zoom_value a, struct gui_zoom_value b)
{
    return a.focal == b.focal && a.wide == b.wide && a.tele == b.tele &&
           a.focus == b.focus && a.settings == b.settings && a.page == b.page &&
           a.contact == b.contact && a.profile == b.profile && a.capture_ready == b.capture_ready;
}
static inline bool gui_zoom_capture_started(const struct gui_zoom_state *s, struct gui_zoom_value a)
{
    return a.capture_ready && s->seen && !s->last.capture_ready;
}
static inline enum gui_zoom_work gui_begin(struct gui_zoom_state *s, bool stop,
                                          struct gui_zoom_value a, struct gui_zoom_value b)
{
    if (stop) { s->closing=true; s->menu_pending=false; }
    if (s->busy) return GUI_SKIP;
    if (s->closing) {
        s->busy = true;
        return GUI_CLOSE;
    }
    if (!gui_same(a,b) || (!(s->menu_pending && a.capture_ready) && s->seen && gui_same(s->last,a))) return GUI_SKIP;
    s->busy = true;
    return s->seen && a.focus != s->last.focus ? GUI_FOCUS : GUI_UPDATE;
}
static inline void gui_finish(struct gui_zoom_state *s, struct gui_zoom_value v, bool accepted)
{
    if (!s->busy) return;
    if (!s->closing && accepted) { s->last=v; s->seen=true; }
    s->busy=false;
}
#endif
