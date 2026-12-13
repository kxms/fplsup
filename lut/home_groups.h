#ifndef FPL_HOME_GROUPS_H
#define FPL_HOME_GROUPS_H
#include <stdint.h>
#include <stdbool.h>
struct sl_row;
/* HDR and zoom have separate, retained banks of native choice rows. */
struct fpl_home_group {
    const struct sl_row *rows;
    uint32_t count;
};
static inline bool fpl_home_group_select(struct fpl_home_group *view,
                                        const struct sl_row *rows, uint32_t count)
{
    if (!view || !rows || (count != 2u && count != 4u))
        return false;
    view->rows = rows;
    view->count = count;
    return true;
}
#endif
