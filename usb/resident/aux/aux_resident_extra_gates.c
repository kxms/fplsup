#include "aux_resident_gate.h"
struct aux_resident_gate aux_resident_list_gate = AUX_RESIDENT_GATE_INITIALIZER;
struct aux_resident_gate aux_resident_converter_gate = AUX_RESIDENT_GATE_INITIALIZER;
extern uint32_t aux_resident_converter_fallback(const struct aux_resident_call *);
/* Converter callback only prepares the descriptor. Always run native work;
 * native return stays wholly resident even after the preparation lease ends. */
uint32_t aux_resident_converter_call(struct aux_resident_gate *gate,
                                    const struct aux_resident_call *call)
{
    struct aux_resident_lease lease = {0};
    if (!call) return UINT32_MAX;
    if (aux_resident_gate_begin(gate, &lease)) {
        (void)aux_resident_gate_invoke(&lease, call);
        aux_resident_gate_end(&lease);
    }
    aux_resident_callback volatile native = aux_resident_converter_fallback;
    return native(call);
}
