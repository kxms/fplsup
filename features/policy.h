#ifndef FPL_FEATURE_POLICY_H
#define FPL_FEATURE_POLICY_H
#include <stdbool.h>
#include <stdint.h>
struct fpl_rect;
typedef void (*fpl_tap_fn)(struct fpl_rect *, double, double, unsigned);
typedef void (*fpl_ratio_fn)(struct fpl_rect *, double);
typedef bool (*fpl_zoom_fn)(uint32_t,uint32_t,uint32_t,uint32_t,uint16_t *);
struct fpl_hdr_curve { float k, scale, ceiling_ev; };
typedef void (*fpl_hdr_fn)(unsigned,struct fpl_hdr_curve *);
struct fpl_display_policies { fpl_tap_fn tap; fpl_ratio_fn desqueeze; fpl_zoom_fn zoom; };
extern struct fpl_display_policies fpl_display_policies;
extern fpl_hdr_fn fpl_hdr_curve_policy;
#endif
