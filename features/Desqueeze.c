#include "../display/geometry.h"
void fpl_desqueeze(struct fpl_rect *out, double squeeze)
{
    if (squeeze >= 1) {
        const double height = out->height / squeeze;
        out->y += (out->height - height) / 2;
        out->height = height;
    } else {
        const double width = out->width * squeeze;
        out->x += (out->width - width) / 2;
        out->width = width;
    }
}
