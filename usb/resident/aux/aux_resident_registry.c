#include "aux_resident_registry.h"
_Atomic uint32_t aux_resident_entries_ready;
int aux_resident_registry_open(struct aux_resident_registry *r,const void *owner,
                               const aux_resident_callback callbacks[4])
{
    return aux_resident_registry_open_with_wait(r, owner, callbacks, 0, 0);
}

int aux_resident_registry_open_with_wait(struct aux_resident_registry *r, const void *owner,
                                        const aux_resident_callback callbacks[4],
                                        struct aux_resident_gate *wait_gate,
                                        aux_resident_callback wait_callback)
{
    if (!r || !owner || !callbacks || r->owner || (!wait_gate != !wait_callback) ||
        (wait_gate && !fpl_observer_drained(&wait_gate->lifetime))) return 0;
    for (unsigned i=0;i<4;i++)
        if (!r->gates[i] || r->gates[i] == wait_gate || !callbacks[i] ||
            !fpl_observer_drained(&r->gates[i]->lifetime)) return 0;
    /* All preconditions checked before first publication; only loader writes
     * closed/open state. Entering callers can only add references afterward. */
    r->owner=owner;
    r->wait_gate=wait_gate;
    for (unsigned i=0;i<4;i++)
        (void)aux_resident_gate_open(r->gates[i],callbacks[i]);
    if (wait_gate)
        (void)aux_resident_gate_open(wait_gate, wait_callback);
    return 1;
}
int aux_resident_registry_close(struct aux_resident_registry *r,const void *owner)
{
    if (!r || !owner) return 0;
    if (!r->owner) return 1;
    if (r->owner!=owner) return 0;
    int drained=1;
    for (unsigned i=0;i<4;i++)
        if (!aux_resident_gate_close(r->gates[i])) drained=0;
    if (r->wait_gate && !aux_resident_gate_close(r->wait_gate)) drained=0;
    if (drained) {
        r->wait_gate=0;
        r->owner=0;
    }
    return drained;
}
