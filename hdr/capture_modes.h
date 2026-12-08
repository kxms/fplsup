#ifndef FPL_HDR_CAPTURE_MODES_H
#define FPL_HDR_CAPTURE_MODES_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

enum fpl_hdr_capture_mode {
    FPL_HDR_CAPTURE_STOCK = 0,
    FPL_HDR_CAPTURE_WITH_DNG = 1,
    FPL_HDR_CAPTURE_JPEG = 2,
};

enum { FPL_HDR_QUALITY_DIAG_TAG = 0x48510000u, FPL_HDR_QUALITY_UNKNOWN = 0xffu };

struct fpl_hdr_quality_row {
    const char *label;
    enum fpl_hdr_capture_mode mode;
};

/* Preserve the row order of the original seven-choice Main/QS resources. */
extern const struct fpl_hdr_quality_row fpl_hdr_quality_rows[2];
extern const char fpl_hdr_quality_menu_key[];

struct fpl_hdr_quality_ops {
    void *context;
    bool (*editable)(void *context);
    int (*get_factory_quality)(void *context, uint32_t *value);
    int (*set_factory_quality)(void *context, uint32_t value);
    int (*publish_row)(void *context, uint32_t row);
};

struct fpl_hdr_quality {
    struct fpl_hdr_quality_ops ops;
    uint32_t factory_count;
    uint32_t jpeg_fine;
    uint32_t dng_jpeg;
    atomic_uint selection;
};

/* Factory IDs come from a verified menu adapter. Init, select and sync are
 * GUI-owner operations. publish_row must not re-enter a selection callback. */
int fpl_hdr_quality_init(struct fpl_hdr_quality *, const struct fpl_hdr_quality_ops *,
                         uint32_t factory_count, uint32_t jpeg_fine, uint32_t dng_jpeg);
int fpl_hdr_quality_select(struct fpl_hdr_quality *, uint32_t row);
int fpl_hdr_quality_sync(struct fpl_hdr_quality *);

/* Main and QS both refer to fpl_hdr_quality_menu_key. The GUI owner registers
 * a resident copy of that name, then uses this callback for both pages. */
int fpl_hdr_quality_menu_selected(void *context, uint32_t row);

/* Call once with the capture request's actual factory quality. Keep the result
 * with that shot; changing the menu must not change a pending file plan. */
enum fpl_hdr_capture_mode fpl_hdr_quality_capture(const struct fpl_hdr_quality *,
                                                  uint32_t factory_quality);

struct fpl_hdr_quality_source {
    const struct fpl_hdr_quality *menu;
    void *context;
    /* Resolve the opaque input to the still callback against this exposure.
     * Return false when the request has no confirmed factory quality. */
    bool (*get_capture_quality)(void *context, uintptr_t capture_request, uint32_t *factory_quality);
};

struct fpl_hdr_shot_quality {
    enum fpl_hdr_capture_mode mode;
    uint32_t factory_quality;
    bool factory_known;
};

struct fpl_hdr_shot_quality fpl_hdr_quality_for_shot(const struct fpl_hdr_quality_source *,
                                                    uintptr_t capture_request);

/* Optional menu build: the composition owner supplies a stable source before
 * enabling menu capture. Keep it live until all HDR callbacks are quiescent. */
#ifdef FPL_HDR_QUALITY_MODES
void fpl_hdr_bind_quality_source(const struct fpl_hdr_quality_source *);
#endif

#endif
