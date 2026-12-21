#include "../display/geometry.h"
static double crop_origin(double position, double origin, double span, double width)
{
    const double centered = position - width / 2;
    const double limit = origin + (span - width);
    if (centered < origin)
        return origin;
    return centered < limit ? centered : limit;
}

void fpl_tap_crop(struct fpl_rect *r, double x, double y, unsigned zoom)
{
    double width=r->width/zoom, height=r->height/zoom;
    r->x=crop_origin(x,r->x,r->width,width);
    r->y=crop_origin(y,r->y,r->height,height);
    r->width=width;
    r->height=height;
}
