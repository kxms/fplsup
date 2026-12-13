#include "transport.h"
#include <stddef.h>
static uint32_t load(uint32_t a){return *(volatile uint32_t*)(uintptr_t)a;}
static void barrier(void){__asm__ volatile("dsb sy":::"memory");}

static uint32_t trb(unsigned ep){uint32_t a=load(ep==1?0xc31e1668:0xc31e166c);return (((a>=0x40000000u&&a<=0x7ffffff0u)||(a>=0xc3000000u&&a<=0xc3fffff0u))&&!(a&15))?a:0;}
static void sync(void*p){(void)p;((void(*)(void))(uintptr_t)0xc000e91c)();barrier();}
static uint32_t armed_trb[2];
static uint32_t out_resource=0x80u;
static unsigned end_sent;
static unsigned halt_previous;
static unsigned idle_parked,idle_begin,idle_cursor,idle_try,idle_probes;
static uint32_t tick_us(void){return ((uint32_t(*)(void))0xc0029320u)();}
/* The stock USB event consumer advances this 64-entry read index
   after consuming each event. Never read/clear its shared wait bits. */
static unsigned cursor(void){return load(0xc31e1b4cu);}
static unsigned dispatching_loss;
static _Atomic unsigned pending_loss;

static unsigned controller_state(void){
 uint32_t ctl=load(0x2100c704u),sts=load(0x2100c70cu);
 return (ctl>>31)|(((sts>>22)&1u)<<1)|(((ctl>>30)&1u)<<2);
}
/* The native disconnect test uses PMU input with the configured mask,
   otherwise DSTS. No driver calls or clock changes from the admission test.
   fp L disconnect predicate returns -1 on SET, +1 on CLEAR for both
   branches. Wait's timeout path takes -1 into native teardown. Require
   a connected baseline and a rising edge from the same source. */
static unsigned sense_source(void){
 if(load(0xc31e160cu)!=1u)return 2u;
 uint32_t mask=load(0xc2f24dfcu);
 return mask && !(mask&(mask-1u))?1u:0u;
}
static unsigned present(unsigned source){
 return source==1u ? !(load(0x2d000314u)&load(0xc2f24dfcu)) :
        source==2u ? !(load(0x2100c70cu)&0x100000u) : 0u;
}
static _Atomic unsigned rx_source,rx_mask;
static unsigned rx_lost(void){
 unsigned src=atomic_load_explicit(&rx_source,memory_order_acquire);
 if(!src || sense_source()!=src)return 0;
 if(src==1u && load(0xc2f24dfcu)!=atomic_load_explicit(&rx_mask,memory_order_relaxed))return 0;
 return !present(src);
}
static int admit(void*p){
 (void)p;
 return !atomic_load_explicit(&pending_loss,memory_order_acquire) && (load(0x2100c720u)&0x24u)==0x24u && load(0xc31e1b48u)!=4u &&
        controller_state()==1u && (load(0xc31e1d6cu)&255u) && !rx_lost();
}
static unsigned armed_bytes[2]={1024,64};
static int arm(void*p,unsigned ep,uint32_t cpu,unsigned n){(void)p;if(ep!=1&&ep!=2)return -1;armed_trb[ep-1]=0;if(ep==1){idle_parked=idle_try=idle_probes=0;out_resource=0x80u;end_sent=0;halt_previous=0;}if(!admit(0)||cpu<0x40000000||cpu>0x7ffffc00u||(cpu&63)||n>1024)return -1;uint32_t a=trb(ep);armed_trb[ep-1]=a;if(!a)return -2;
 if(ep==1){
  unsigned src=sense_source();
  atomic_store_explicit(&rx_mask,load(0xc2f24dfcu),memory_order_relaxed);
  atomic_store_explicit(&rx_source,present(src)?src:0,memory_order_release);
 }
 volatile uint32_t*t=(volatile uint32_t*)(uintptr_t)a;armed_bytes[ep-1]=n;t[0]=cpu-0x40000000u;t[1]=0;t[2]=n;t[3]=0x813;sync(0);int result=((int(*)(unsigned))(uintptr_t)0xc01e3401)(ep==1?2:5);
 if(ep==1 && !result){
  idle_begin=tick_us();idle_cursor=cursor();
  barrier();
  uint32_t id=load(0xc31e1e38u),cmd=load(0x2100c82cu);
  if(id<0x80u && (cmd&0xf40fu)==6u && ((cmd>>16)&127u)==id)out_resource=id;
 }
 return result;
}
static int done(void*p,unsigned ep){(void)p;uint32_t a=trb(ep);if(!a)return -1;sync(0);if(load(a+12)&1)return -1;unsigned residual=load(a+8)&0xffffff,armed=armed_bytes[ep-1];return residual<=armed?(int)(armed-residual):-1;}
static void wait(void*p,unsigned ep,unsigned ms){
 (void)p;
 /* Use the same single wait step as the stock OUT wrapper. The caller
    checks admission immediately after return and retires this OUT on
    the same worker, before forwarding the consumed disconnect. */
 if(ep==1u && admit(0)){
  int result=((int(*)(unsigned,unsigned,unsigned))(uintptr_t)0xc01e13b1)(1u,0u,ms<2u?ms:2u);
  if(result==-4){
   atomic_store_explicit(&pending_loss,1u,memory_order_release);
  }
  return;
 }
 if(ep==2u && admit(0))((int(*)(unsigned,unsigned))(uintptr_t)0xc01e1701)(ep,ms<=20?ms:20);
}
static int cancel(void*p,unsigned ep){(void)p;if(ep==1&&(end_sent||controller_state()!=1u))return -1;if(!admit(0)||(ep!=1&&ep!=2))return -1;unsigned physical=ep==1?2:5;uint32_t resource=0xc31e1e30u+4u*physical,before=load(resource);((void(*)(unsigned))(uintptr_t)0xc01e35c9)(ep);sync(0);
 /* Native EndTransfer discards its helper's error. Confirm the controller's
    command is no longer active and has no error status before acknowledging.
    The resource table is at driver+820, as used by official EndTransfer. */
 uint32_t command=load(0x2100c80cu+16u*physical);if(load(resource)<0x80u||(command&0x400u)||(command&0xf000u))return -2;
 if(before<0x80u)return (command&15u)==8u?0:-3;
 uint32_t a=trb(ep);return a&&!(load(a+12)&1u)?0:-4;}
static int read(void*p,uint32_t a,uint8_t*d,unsigned n){(void)p;if(!n||n>36||a<0xc0000000u||a>0xc0730000u-n)return -1;const volatile uint8_t*s=(const volatile uint8_t*)(uintptr_t)a;for(unsigned i=0;i<n;i++)d[i]=s[i];return 0;}
static void end_rx(void){((void(*)(unsigned))(uintptr_t)0xc01e35c9)(1u);}
/* A lost connection alone says nothing about DMA ownership. Observe the
   original descriptor twice. Only the stock driver may end a live OUT request. */
/* A disconnect edge can precede endpoint masking. Recheck it at each
   ownership check and again immediately before ending this request. */
static int same_loss(uint32_t mask,uint32_t state,unsigned cause){
 if((load(0x2100c720u)&0x24u)!=mask||load(0xc31e1b48u)!=state)return 0;
 if(cause==5u)return mask==0x24u && admit(0) && (end_sent || cursor()==idle_cursor);
 if(mask==4u)return 1;
 if(mask!=0x24u || controller_state()!=1u)return 0;
 if(cause==4u)return dispatching_loss && atomic_load_explicit(&pending_loss,memory_order_acquire);
 return cause==3u ? !(load(0xc31e1d6cu)&255u) :
        cause && cause==rx_source && rx_lost();
}
static int stop_rx(uint32_t a,uint32_t cpu,uint32_t state,uint32_t mask,unsigned cause){
 uint32_t first_cmd=0,first_resource=0;
 for(unsigned pass=0;pass<2;pass++){
  sync(0);
  if(!same_loss(mask,state,cause))return 13;
  if(!a||trb(1)!=a||load(0xc31e1c9cu)!=0u)return 6;
  if(load(a)!=cpu-0x40000000u||load(a+4))return 7;
  if((load(a+8)&0xffffffu)>armed_bytes[0])return 9;
  if(cause==5u && !end_sent && (load(a+8)!=armed_bytes[0] || load(a+12)!=0x813u))return 13;
  uint32_t cmd=load(0x2100c82cu),resource=load(0xc31e1e38u);
  if(!pass){first_cmd=cmd;first_resource=resource;}
  else if(first_cmd!=cmd||first_resource!=resource)return 13;
  if(cmd&0x400u){return 11;}
  if(cmd&0xf000u)return 12;
  if(end_sent){
   if(resource!=0x80u || (cmd&15u)!=8u || ((cmd>>16)&127u)!=out_resource)return 14;
  }else if(resource==0x80u){
   if(load(a+12)&1u)return 8;
  }else{
   if(resource>=0x80u||resource!=out_resource||((cmd>>16)&127u)!=resource||
      (cmd&15u)!=6u||load(0xc31e1d14u)!=1u)return 10;
   if(!(load(a+12)&1u))return 10;
   if(pass==0)continue;
   barrier();
   if(trb(1)!=a||load(0xc31e1e38u)!=resource||load(0x2100c82cu)!=cmd||
      load(0xc31e1c9cu)!=0u||load(0xc31e1b48u)!=state||
      !same_loss(mask,state,cause))return 13;
   if(controller_state()!=1u)return 4;
   if(controller_state()!=1u||load(0x2100c82cu)!=cmd||
      load(0xc31e1e38u)!=resource||trb(1)!=a||!(load(a+12)&1u)||
      (cause==5u && (load(a+8)!=armed_bytes[0] || load(a+12)!=0x813u)) ||
      !same_loss(mask,state,cause)){
    return 13;
   }
   end_sent=1;
   end_rx();
   barrier();
   return 14;
  }
  barrier();
  if(trb(1)!=a||load(0xc31e1e38u)!=resource||load(0x2100c82cu)!=cmd||
     !same_loss(mask,state,cause))return 13;
 }
 return end_sent ? 3 : 0;
}
/* fp L 3.02: stock shutdown ends configured transfers, drops RUN,
   observes DEVCTRLHLT, clears seven endpoint flags and finally the
   driver active word. The resource sentinel alone precedes EndTransfer.
   Require an independent return of the very same OUT TRB (fpSup HWO
   rule). Never change the TRB, re-arm the endpoint or deliver its data.
   Only usable by the shutting-down worker, never for hot reconnect. */
static int halted_rx(uint32_t a,uint32_t cpu,uint32_t mask,uint32_t state,unsigned stopping){
 sync(0);
 unsigned bits=(state&7u)<<10;
 if(state==1u)bits|=1u;
 if(!load(0xc31e1c80u))bits|=2u;
 unsigned ep_flags=0;
 for(unsigned i=0;i<7;i++)ep_flags|=load(0xc31e1c94u+16u*i);
 if(!(ep_flags&1u))bits|=4u;
 if(load(0xc31e1e38u)==0x80u)bits|=8u;
 if(a && trb(1)==a && !load(0xc31e1c9cu)){
  bits|=16u;
  if(load(a)==cpu-0x40000000u && !load(a+4))bits|=32u;
  if(!(load(a+12)&1u))bits|=64u;
  if((load(a+8)&0xffffffu)<=armed_bytes[0])bits|=128u;
 }
 if(out_resource<0x80u)bits|=256u;
 barrier();
 if(controller_state()==2u && load(0xc31e1b48u)==state &&
    (load(0x2100c720u)&0x24u)==mask)bits|=512u;
 if(!stopping || (bits&1023u)!=1023u){
  halt_previous=0;
  if(!(bits&16u))return 6;
  if(!(bits&32u))return 7;
  if(!(bits&64u))return 8;
  if(!(bits&128u))return 9;
  return 10;
 }
 /* A second owner iteration, separated by the existing worker delay,
    must independently confirm the same terminal state. */
 unsigned key=1u+mask;
 if(halt_previous!=key){halt_previous=key;return 13;}
 return 16;
}
static int check_retired(void*p,unsigned ep,uint32_t cpu,unsigned stopping){
 (void)p;
 if(ep!=1&&ep!=2)return 4;
 uint32_t a=armed_trb[ep-1],physical=ep==1?2u:5u;
 /* DALEPENA reflects endpoint enables, not cable presence. Require
    a stable offline indication in addition to terminal DMA evidence. */
 uint32_t mask=load(0x2100c720u)&0x24u,state=load(0xc31e1b48u);
 if(ep==1u){
  unsigned hardware=controller_state();
  unsigned cause=dispatching_loss?4u:rx_lost()?rx_source:(!(load(0xc31e1d6cu)&255u)?3u:0u);
  if(hardware==2u && !end_sent && !(mask&32u))
   return halted_rx(a,cpu,mask,state,stopping);
  halt_previous=0;
  if((mask==4u || (mask==0x24u && cause && hardware==1u)) && state!=4u){
   unsigned sent=end_sent;
   int r=stop_rx(a,cpu,state,mask,cause);
   /* Use the same two-pass receipt check before the native stop can
      turn the clock off. A late receipt is rechecked at shutdown. */
   if(!sent && end_sent)r=stop_rx(a,cpu,state,mask,cause);
   return r;
  }
 }
 if(ep==1u && end_sent)return 13;
 if(mask && state!=4u)return 5;
 for(unsigned pass=0;pass<2;pass++){
  sync(0);
  if((load(0x2100c720u)&0x24u)!=mask||load(0xc31e1b48u)!=state)return 13;
  if(!a||trb(ep)!=a)return 6;
  if(load(a)!=cpu-0x40000000u||load(a+4))return 7;
  if(load(a+12)&1u)return 8;
  if((load(a+8)&0xffffffu)>armed_bytes[ep-1])return 9;
  if(load(0xc31e1e30u+4u*physical)<0x80u)return 10;
  uint32_t cmd=load(0x2100c80cu+16u*physical);
  if(cmd&0x400u)return 11;
  if(cmd&0xf000u)return 12;
  barrier();
  if(trb(ep)!=a||(load(0x2100c720u)&0x24u)!=mask||load(0xc31e1b48u)!=state)return 13;
 }
 return 0;
}
/* Only the OUT owner can consume -4. Forward exactly once, even if the
   request no longer matches. Stock stop is never a release receipt. */
static int retired(void*p,unsigned ep,uint32_t cpu,unsigned stopping){
 if(ep!=1u || !atomic_load_explicit(&pending_loss,memory_order_acquire))
  return check_retired(p,ep,cpu,stopping);
 dispatching_loss=1;
 int result=check_retired(p,ep,cpu,stopping);
 dispatching_loss=0;
 ((void(*)(void))(uintptr_t)0xc01e3779)();
 atomic_store_explicit(&pending_loss,0u,memory_order_release);
 return result;
}
/* Avoid racing the stock global waiter on unplug. On a quiet connection
   retire one untouched OUT while RUN is set, then wait for bus activity
   (including OUT XferNotReady) before accepting another request. The
   cursor is only a wake hint, never evidence of a DMA completion. */
static int idle_out(void *ctx,unsigned stage,uint32_t cpu){
 (void)ctx;
 unsigned cur=cursor();
 if(stage==2u){idle_parked=0;return 0;} /* confirmed park ended at disconnect */
 if(stage==0u){
  if(!idle_parked)return 0;
  if(cur==idle_cursor || cur>=64u || !admit(0) || (load(0xc31e1d00u)&3u))return 1;
  /* Do not replace a new native owner or re-arm on a stale connection. */
  if(!armed_trb[0] || trb(1)!=armed_trb[0] || load(0xc31e1e38u)!=0x80u ||
     load(0xc31e1c9cu)!=0u || (load(0x2100c82cu)&0xf400u) ||
     load(armed_trb[0])!=cpu-0x40000000u || load(armed_trb[0]+4u))return 1;
  return 0;
 }
 if(stage!=1u || out_resource>=128u || !armed_trb[0])return 0;
 if(!end_sent){
  if(cur>=64u){return 0;}
  if(cur!=idle_cursor){idle_cursor=cur;idle_begin=tick_us();return 0;}
  if(tick_us()-idle_begin<1500000u)return 0;
  idle_begin=tick_us();
  if(!admit(0) || (load(0xc31e1d00u)&3u)){return 0;}
  idle_try=1;
 }else if(!idle_try || idle_probes>=8u)return -1;
 uint32_t state=load(0xc31e1b48u);
 int r=stop_rx(armed_trb[0],cpu,state,0x24u,5u);
 if(!end_sent){idle_try=0;return 0;}
 if(r==14 && !idle_probes)r=stop_rx(armed_trb[0],cpu,state,0x24u,5u);
 idle_probes++;
 if(r!=3)return -1;
 idle_parked=1;
 return 3;
}
static const struct fpl_usb_io io={0,admit,arm,done,wait,cancel,sync,read,retired,idle_out};
const struct fpl_usb_io*fpl_usb_native_io(void){return &io;}
#include "native_pins.h"
int fpl_usb_native_profile(void){for(unsigned i=0;i<sizeof pins/sizeof pins[0];i++)for(unsigned j=0;j<pins[i].n;j++)if(*(volatile uint8_t*)(uintptr_t)(pins[i].a+j)!=pins[i].b[j])return -1;return 0;}
