#ifndef FPL_LCD_SUBMIT_STATUS_H
#define FPL_LCD_SUBMIT_STATUS_H
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>
struct fpl_lcd_submit_status {
    uint32_t record,value;
    _Atomic uint32_t last_live;
    _Atomic bool release_failed;
    volatile uint32_t *trace; /* owned [record,value,sequence], no IO */
};
/* Only the existing GUI owner writes record/value. first is the first failed
 * stop attempt; last also records a later acceptance. Values are observations,
 * never an admission decision or substitute for a native completion. */
static inline void fpl_lcd_submit_note(struct fpl_lcd_submit_status *s,bool stopping,
        unsigned code,uint32_t value,unsigned first,unsigned second)
{
    if(!stopping)return;
    unsigned initial=s->record&255u;
    if(!initial && code>=10u && code<=36u)initial=code;
    s->value=value;
    s->record=initial|((code&255u)<<8)|((first&255u)<<16)|((second&255u)<<24);
    if(s->trace){
        const uint32_t seq=s->trace[2];s->trace[2]=seq+1u;
        atomic_thread_fence(memory_order_release);s->trace[0]=s->record;s->trace[1]=s->value;
        atomic_thread_fence(memory_order_release);s->trace[2]=seq+2u;
    }
}
#endif
