#include "aux_resident_registry.h"
#include "aux_resident_install.h"
#include "aux_task_window_snapshot.h"
extern struct aux_resident_gate aux_resident_list_gate,aux_resident_hw_gate,
 aux_resident_converter_gate,aux_resident_context_gate;
extern void aux_resident_list_entry(void),aux_resident_hw_entry(void),
 aux_resident_converter_entry(void),aux_resident_context_entry(void);
#ifdef FPL_RESIDENT_AUX_WAIT_INSTALL
extern struct aux_resident_gate aux_resident_wait_gate;
extern void aux_resident_wait_entry(void);
#endif
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
extern struct aux_resident_gate aux_resident_picture_gate,aux_resident_touch_gate;
extern struct aux_resident_gate aux_resident_gui_gate;
extern void aux_resident_picture_entry(void),aux_resident_touch_entry(void),aux_resident_gui_entry(void);
#endif
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
extern void fv_entry(void);
#endif
enum { INSTALL_SITE_COUNT = 4
#ifdef FPL_RESIDENT_AUX_WAIT_INSTALL
 + 1
#endif
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 + 3
#endif
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
 + 1
#endif
};
volatile uint32_t aux_resident_install_diag[8]={0x31495341u};
static const uint32_t sites[INSTALL_SITE_COUNT]={
 0xc0189720u,0xc0194c78u,0xc0149550u,0xc01b4f38u,
#ifdef FPL_RESIDENT_AUX_WAIT_INSTALL
 0xc01f570cu,
#endif
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 0xc02ed140u,0xc050f408u,0xc05255f0u,
#endif
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
 0xc05e1dccu,
#endif
};
static const uint32_t stock[INSTALL_SITE_COUNT][2]={
 {0x4bf0e92du,0x903db0d1u},{0x4ff0e92du,0x4604b0d2u},
 {0x45f0e92du,0x460c4605u},{0x4ff0e92du,0xf64ab0a8u},
#ifdef FPL_RESIDENT_AUX_WAIT_INSTALL
 {0xe92d0010u,0xe28d4004u},
#endif
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 {0xe92d48f0u,0xe24dd014u},{0xe92d4030u,0xe1a04000u},{0xe3a01000u,0},
#endif
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
 {0x60681840u,0x60289800u},
#endif
};
static const uint32_t branches[INSTALL_SITE_COUNT]={
 0xf000f8dfu,0xf000f8dfu,0xf000f8dfu,0xf000f8dfu,
#ifdef FPL_RESIDENT_AUX_WAIT_INSTALL
 0xe51ff004u,
#endif
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 0xe51ff004u,0xe51ff004u,0xeafb52acu,
#endif
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
 0xf000f8dfu,
#endif
};
static uint32_t site_bytes(unsigned index)
{
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 if(sites[index]==0xc05255f0u)return 4u;
#else
 (void)index;
#endif
 return 8u;
}
static int journal_covers(uint32_t address,uint32_t bytes)
{
 if((address&3u)||address<0x40000000u||!bytes||bytes>8192u||address>0x80000000u-bytes)return 0;
 const uint32_t *p=(const uint32_t *)(uintptr_t)address;uint32_t at=0,found=0;
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 int trampoline_covered=0;
#endif
 while(bytes-at>=4u){
  uint32_t dest=p[at/4u];
  if(!dest)return found==((1u<<INSTALL_SITE_COUNT)-1u)
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
                 && trampoline_covered
#endif
                 ;
  if(bytes-at<8u)return 0;
  uint32_t n=p[at/4u+1];
  if(!n||(n&3u)||n>bytes-at-8u)return 0;
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
  if(dest==0xc03fa090u&&n==408u&&
     p[at/4u+2u+6u]==0xe5901004u&&p[at/4u+2u+7u]==0xe28d0010u)
   trampoline_covered=1;
#endif
  for(unsigned i=0;i<INSTALL_SITE_COUNT;i++){
   const uint32_t size=site_bytes(i);
   if((uint64_t)dest+n<=sites[i]||dest>=sites[i]+size)continue;
   if(dest!=sites[i]||n!=size||(found&(1u<<i))||
      p[at/4u+2]!=stock[i][0]||(size==8u&&p[at/4u+3]!=stock[i][1]))return 0;
   found|=1u<<i;
  }
  at+=8u+n;
 }
 return found==((1u<<INSTALL_SITE_COUNT)-1u)
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
        && trampoline_covered
#endif
        ;
}
int aux_resident_install(uint32_t journal,uint32_t journal_bytes)
{
 uint32_t targets[INSTALL_SITE_COUNT]={(uint32_t)(uintptr_t)aux_resident_list_entry,
  (uint32_t)(uintptr_t)aux_resident_hw_entry,(uint32_t)(uintptr_t)aux_resident_converter_entry,
  (uint32_t)(uintptr_t)aux_resident_context_entry,
#ifdef FPL_RESIDENT_AUX_WAIT_INSTALL
  (uint32_t)(uintptr_t)aux_resident_wait_entry,
#endif
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
  (uint32_t)(uintptr_t)aux_resident_picture_entry,
  (uint32_t)(uintptr_t)aux_resident_touch_entry,
  0xc03fa0a8u,
#endif
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
  (uint32_t)(uintptr_t)fv_entry,
#endif
 };
 struct aux_resident_gate *gates[INSTALL_SITE_COUNT]={&aux_resident_list_gate,&aux_resident_hw_gate,
  &aux_resident_converter_gate,&aux_resident_context_gate,
#ifdef FPL_RESIDENT_AUX_WAIT_INSTALL
  &aux_resident_wait_gate,
#endif
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
  &aux_resident_picture_gate,&aux_resident_touch_gate,&aux_resident_gui_gate,
#endif
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
  0, /* No unloadable callback is invoked by the resident file-view entry. */
#endif
 };
 uint32_t midr,l2;
 aux_resident_install_diag[1]++;
 __asm__ volatile("mrc p15,0,%0,c0,c0,0":"=r"(midr));
 if(midr!=0x410fc075u){aux_resident_install_diag[2]=1;return 0;}
 __asm__ volatile("mrc p15,1,%0,c9,c0,2":"=r"(l2));
 if(l2&0x03000000u){aux_resident_install_diag[2]=2;return 0;}
 if(!journal_covers(journal,journal_bytes)){aux_resident_install_diag[2]=3;return 0;}
 uint32_t mask=((uint32_t(*)(void))0xc000ec14u)(),error=0;
 /* Require ordinary, previously unmasked SVC task context, not IRQ nesting. */
 if((mask&0xdfu)!=0x13u||*(const volatile uint32_t *)0xc3033268u){error=4;goto end;}
 const uint32_t current=aux_task_window_current();
 if(!current){error=5;goto end;}
 if(atomic_load_explicit(&aux_resident_entries_ready,memory_order_acquire)){
  for(unsigned i=0;i<INSTALL_SITE_COUNT;i++){
   const volatile uint32_t *s=(const volatile uint32_t *)(uintptr_t)sites[i];
   if(s[0]!=branches[i]||(stock[i][1]&&s[1]!=targets[i])){error=6;goto end;}
  }
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
  if(*(const volatile uint32_t *)(uintptr_t)0xc03fa0a8u!=0xe51ff004u||
     *(const volatile uint32_t *)(uintptr_t)0xc03fa0acu!=(uint32_t)(uintptr_t)aux_resident_gui_entry){error=6;goto end;}
#endif
  goto end;
 }
 for(unsigned i=0;i<INSTALL_SITE_COUNT;i++){
  const volatile uint32_t *s=(const volatile uint32_t *)(uintptr_t)sites[i];
  if((gates[i]&&!fpl_observer_drained(&gates[i]->lifetime))||s[0]!=stock[i][0]||
     (stock[i][1]&&s[1]!=stock[i][1])){error=7;goto end;}
 }
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 if(*(const volatile uint32_t *)(uintptr_t)0xc03fa0a8u!=0xe5901004u||
    *(const volatile uint32_t *)(uintptr_t)0xc03fa0acu!=0xe28d0010u){error=12;goto end;}
#endif
 struct aux_task_window_result window;
 error=aux_task_window_validate(current,&window);
 aux_resident_install_diag[3]=window.yielded;
 if(error){
  aux_resident_install_diag[4]=window.task;
  aux_resident_install_diag[5]=window.status;
  goto end;
 }
 /* No scheduler/native calls between the successful scan and publication.
  * The single PE remains IRQ/FIQ-masked through both cache maintenance calls. */
 for(unsigned i=0;i<INSTALL_SITE_COUNT;i++){
  volatile uint32_t *s=(volatile uint32_t *)(uintptr_t)sites[i];
  if(stock[i][1])s[1]=targets[i];
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
  else if(sites[i]==0xc05255f0u){
   volatile uint32_t *trampoline=(volatile uint32_t *)(uintptr_t)0xc03fa0a8u;
   trampoline[0]=0xe51ff004u;
   trampoline[1]=(uint32_t)(uintptr_t)aux_resident_gui_entry;
  }
#endif
  s[0]=branches[i];
 }
 ((void(*)(void))0xc000e91cu)();
 ((void(*)(void))0xc000eabcu)();
 for(unsigned i=0;i<INSTALL_SITE_COUNT;i++){
  const volatile uint32_t *s=(const volatile uint32_t *)(uintptr_t)sites[i];
  if(s[0]!=branches[i]||(stock[i][1]&&s[1]!=targets[i])){error=10;goto end;}
 }
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 if(*(const volatile uint32_t *)(uintptr_t)0xc03fa0a8u!=0xe51ff004u||
    *(const volatile uint32_t *)(uintptr_t)0xc03fa0acu!=(uint32_t)(uintptr_t)aux_resident_gui_entry){error=10;goto end;}
#endif
 atomic_store_explicit(&aux_resident_entries_ready,1,memory_order_release);
 aux_resident_install_diag[6]=1;
end:
 aux_resident_install_diag[2]=error;
 ((void(*)(uint32_t))0xc000ec24u)(mask);
 return error==0;
}
