#ifndef FPL_LOADER_REBASE_H
#define FPL_LOADER_REBASE_H
#include <stdint.h>
typedef struct { uint32_t offset,type,value,movable; } FplLoaderFixup;
/* src and dst must not overlap. Value is the complete link expression, not
 * just the encoded MOVT halfword. Validate everything before copying. */
int fpl_loader_rebase(void *dst,uint32_t capacity,const void *src,uint32_t bytes,
 uint32_t old_base,uint32_t new_base,const FplLoaderFixup *fix,uint32_t count);
#endif
