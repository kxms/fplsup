#ifndef AUX_RESIDENT_REGISTRY_H
#define AUX_RESIDENT_REGISTRY_H
#include "aux_resident_gate.h"
#define FPL_RESIDENT_AUX_ABI 6u
#define FPL_RESIDENT_AUX_COUNT 4u
/* Boot installer publishes only after all four permanent sites are ready. */
extern _Atomic uint32_t aux_resident_entries_ready;
struct aux_resident_registry {
    const void *owner;
    struct aux_resident_gate *gates[4];
    struct aux_resident_gate *wait_gate;
};
/* Loader-serialized. Register only after all module callback state is ready.
 * This registry does not install entry patches; boot code must do that first. */
int aux_resident_registry_open(struct aux_resident_registry *,const void *,
                               const aux_resident_callback [4]);
/* Optional wait callback returns admission in phase 0, receives raw status in phase 1,
 * and shares the four ordinary auxiliary callbacks' owner and closure. */
int aux_resident_registry_open_with_wait(struct aux_resident_registry *, const void *,
                                        const aux_resident_callback [4],
                                        struct aux_resident_gate *, aux_resident_callback);
int aux_resident_registry_close(struct aux_resident_registry *,const void *);
#endif
