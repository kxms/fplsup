#ifndef FPL_LOADER_API_H
#define FPL_LOADER_API_H
#include <stdint.h>
/* Passed by FPL cold stage2 in r1. r0 remains resolved own entry address.
 * This storage and copied callback belong to shared loader; do not free.
 * Install owned ctx first, then stop pointer with release publication and
 * cache publication BEFORE arming any producer/menu hooks. */
/* First six words retain their existing offsets. New FPL profiles append a
 * quiescence check and failure flag: a stop timeout must not authorize restore.
 * Old frozen packages keep their original private copied callback/header.
 */
typedef struct {uint32_t vtable,callback,journal,stop_fn,stop_ctx,grace_fn,quiesce_fn,restore_failed;} FplLoaderApi;
#endif
