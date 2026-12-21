#include "policy.h"
void fpl_hdr_curve(unsigned strength, struct fpl_hdr_curve *out)
{
    /* k, gain scale and exposure ceiling in EV. */
    if (strength == 2)
        *out = (struct fpl_hdr_curve){1.5f,2.0f,4.0f};
    else if (strength == 1)
        *out = (struct fpl_hdr_curve){1.2f,1.5f,3.3f};
    else
        *out = (struct fpl_hdr_curve){0.8f,1.0f,2.6f};
}
