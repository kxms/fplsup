#include "transport.h"
#include <stddef.h>
static uint32_t load(uint32_t a){return *(volatile uint32_t*)(uintptr_t)a;}
static void barrier(void){__asm__ volatile("dsb sy":::"memory");}
static int admit(void*p){(void)p;return (load(0x2100c720)&0x24)==0x24&&load(0xc31e1b48)!=4;}
static uint32_t trb(unsigned ep){uint32_t a=load(ep==1?0xc31e1668:0xc31e166c);return (((a>=0x40000000u&&a<=0x7ffffff0u)||(a>=0xc3000000u&&a<=0xc3fffff0u))&&!(a&15))?a:0;}
static void sync(void*p){(void)p;((void(*)(void))(uintptr_t)0xc000e91c)();barrier();}
static unsigned armed_bytes[2]={1024,64};
static int arm(void*p,unsigned ep,uint32_t cpu,unsigned n){(void)p;if(!admit(0)||(ep!=1&&ep!=2)||cpu<0x40000000||cpu>0x7ffffc00u||(cpu&63)||n>1024)return -1;uint32_t a=trb(ep);if(!a)return -2;volatile uint32_t*t=(volatile uint32_t*)(uintptr_t)a;armed_bytes[ep-1]=n;t[0]=cpu-0x40000000u;t[1]=0;t[2]=n;t[3]=0x813;sync(0);return ((int(*)(unsigned))(uintptr_t)0xc01e3401)(ep==1?2:5);}
static int done(void*p,unsigned ep){(void)p;uint32_t a=trb(ep);if(!a)return -1;sync(0);if(load(a+12)&1)return -1;unsigned residual=load(a+8)&0xffffff,armed=armed_bytes[ep-1];return residual<=armed?(int)(armed-residual):-1;}
static void wait(void*p,unsigned ep,unsigned ms){(void)p;if(admit(0))((int(*)(unsigned,unsigned))(uintptr_t)0xc01e1701)(ep,ms<=20?ms:20);}
static int cancel(void*p,unsigned ep){(void)p;if(!admit(0)||(ep!=1&&ep!=2))return -1;unsigned physical=ep==1?2:5;uint32_t resource=0xc31e1e30u+4u*physical,before=load(resource);((void(*)(unsigned))(uintptr_t)0xc01e35c9)(ep);sync(0);
 /* Native EndTransfer discards its helper's error. Confirm the controller's
    command is no longer active and has no error status before acknowledging.
    The resource table is at driver+820, as used by official EndTransfer. */
 uint32_t command=load(0x2100c80cu+16u*physical);if(load(resource)<0x80u||(command&0x400u)||(command&0xf000u))return -2;
 if(before<0x80u)return (command&15u)==8u?0:-3;
 uint32_t a=trb(ep);return a&&!(load(a+12)&1u)?0:-4;}
static int read(void*p,uint32_t a,uint8_t*d,unsigned n){(void)p;if(!n||n>36||a<0xc0000000u||a>0xc0730000u-n)return -1;const volatile uint8_t*s=(const volatile uint8_t*)(uintptr_t)a;for(unsigned i=0;i<n;i++)d[i]=s[i];return 0;}
static const struct fpl_usb_io io={0,admit,arm,done,wait,cancel,sync,read};
const struct fpl_usb_io*fpl_usb_native_io(void){return &io;}
#include "native_pins.h"
int fpl_usb_native_profile(void){for(unsigned i=0;i<sizeof pins/sizeof pins[0];i++)for(unsigned j=0;j<pins[i].n;j++)if(*(volatile uint8_t*)(uintptr_t)(pins[i].a+j)!=pins[i].b[j])return -1;return 0;}
