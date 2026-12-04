#include "aux_resident_gate.h"
struct aux_resident_gate aux_resident_context_gate = AUX_RESIDENT_GATE_INITIALIZER;
extern uint32_t aux_resident_context_fallback(const struct aux_resident_call *);
/* One lease spans prepare, native execution and optional finish. The finish
 * frame keeps original args[1..3]/origin, replaces args[0] with native result,
 * and sets phase=1. Only a nonzero prepare result requests finish. */
uint32_t aux_resident_context_call(struct aux_resident_gate *gate,
                                  const struct aux_resident_call *call)
{
    struct aux_resident_lease lease = {0};
    if (!call) return UINT32_MAX;
    int admitted = aux_resident_gate_begin(gate, &lease);
    uint32_t finish = admitted ? aux_resident_gate_invoke(&lease, call) : 0;
    aux_resident_callback volatile native = aux_resident_context_fallback;
    uint32_t result = native(call);
    if (finish) {
        struct aux_resident_call returned = *call;
        returned.args[0] = result;
        returned.phase = 1;
        (void)aux_resident_gate_invoke(&lease, &returned);
    }
    if (admitted) aux_resident_gate_end(&lease);
    return result;
}
