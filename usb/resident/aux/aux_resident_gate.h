#ifndef AUX_RESIDENT_GATE_H
#define AUX_RESIDENT_GATE_H
#include "observer_lifetime.h"
#include "aux_resident_call.h"

/* This gate, lease storage, dispatch/exit code and fallback must be resident.
 * Only the loader publishes/closes callbacks. Permanent native entry adapters
 * must be installed before their callers start, never rewritten on detach. */
typedef uint32_t (*aux_resident_callback)(const struct aux_resident_call *);
struct aux_resident_gate {
    struct fpl_observer_lifetime lifetime;
    aux_resident_callback callback;
};
struct aux_resident_lease {
    struct aux_resident_gate *gate;
    aux_resident_callback callback;
    uint32_t active;
};
#define AUX_RESIDENT_GATE_INITIALIZER {{FPL_OBSERVER_CLOSED}, 0}
int aux_resident_gate_open(struct aux_resident_gate *, aux_resident_callback);
int aux_resident_gate_begin(struct aux_resident_gate *, struct aux_resident_lease *);
uint32_t aux_resident_gate_invoke(const struct aux_resident_lease *, const struct aux_resident_call *);
void aux_resident_gate_end(struct aux_resident_lease *);
int aux_resident_gate_close(struct aux_resident_gate *);
uint32_t aux_resident_gate_call(struct aux_resident_gate *, const struct aux_resident_call *, aux_resident_callback);
#endif
