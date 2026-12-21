#ifndef FPL_CHAIN_SERVICE_H
#define FPL_CHAIN_SERVICE_H
#include <stdint.h>

/* Loader v4 consumers call svc->find(svc, FPL_CHAIN_ID). No plugin pointers
 * escape into clients that may outlive the current USB image. */
#define FPL_CHAIN_ID 0x434c5046u /* FPLC */
#define FPL_CHAIN_ABI 1u
enum { FPL_CAPTURE = 0, FPL_DISPLAY = 1, FPL_CHAIN_COUNT = 2 };

struct fpl_chain_service {
    uint32_t version, bytes;
    /* Zero means unoccupied. A generation identifies one manager load,
     * not a promise that an in-flight callback has finished. */
    uint32_t (*generation)(uint32_t chain);
};

#ifdef FPL_RESIDENT_LUT_BOOT
#include "sloader4.h"
extern struct fpl_chain_service fpl_chains;
static inline int fpl_publish_chains(struct sl_svc *svc)
{
    /* The adapter initializes the registry before publishing svc->version. */
    if (!svc || !svc->provide || !svc->find)
        return SL_BADARG;
    int rc = svc->provide(svc, FPL_CHAIN_ID, &fpl_chains);
    if (rc != SL_OK)
        return rc;
    return svc->find(svc, FPL_CHAIN_ID) == &fpl_chains ? SL_OK : SL_CONFLICT;
}
#endif
#endif
