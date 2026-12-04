#include "aux_resident_gate.h"

int aux_resident_gate_open(struct aux_resident_gate *gate, aux_resident_callback callback)
{
    if (!gate || !callback || !fpl_observer_drained(&gate->lifetime))
        return 0;
    /* Loader serialization is required across open/close, as for observers. */
    gate->callback = callback;
    atomic_store_explicit(&gate->lifetime.state, 0, memory_order_release);
    return 1;
}

int aux_resident_gate_begin(struct aux_resident_gate *gate, struct aux_resident_lease *lease)
{
    if (!gate || !lease || lease->active || !fpl_observer_enter(&gate->lifetime))
        return 0;
    aux_resident_callback callback = gate->callback;
    if (!callback) {
        fpl_observer_leave(&gate->lifetime);
        return 0;
    }
    lease->gate = gate;
    lease->callback = callback;
    lease->active = 1;
    return 1;
}

uint32_t aux_resident_gate_invoke(const struct aux_resident_lease *lease,
                                 const struct aux_resident_call *call)
{
    return lease && lease->active && call ? lease->callback(call) : UINT32_MAX;
}

void aux_resident_gate_end(struct aux_resident_lease *lease)
{
    if (!lease || !lease->active)
        return;
    struct aux_resident_gate *gate = lease->gate;
    /* No later instruction dereferences the module callback. A context lease
     * may span native processing, but must finish from resident exit code. */
    lease->active = 0;
    lease->callback = 0;
    lease->gate = 0;
    fpl_observer_leave(&gate->lifetime);
}

int aux_resident_gate_close(struct aux_resident_gate *gate)
{
    if (!gate)
        return 0;
    fpl_observer_close(&gate->lifetime);
    if (!fpl_observer_drained(&gate->lifetime))
        return 0;
    gate->callback = 0;
    return 1;
}

uint32_t aux_resident_gate_call(struct aux_resident_gate *gate,
                               const struct aux_resident_call *call,
                               aux_resident_callback fallback)
{
    struct aux_resident_lease lease = {0};
    if (!call || !fallback)
        return UINT32_MAX;
    if (!aux_resident_gate_begin(gate, &lease))
        return fallback(call);
    uint32_t result = aux_resident_gate_invoke(&lease, call);
    aux_resident_gate_end(&lease);
    return result;
}
