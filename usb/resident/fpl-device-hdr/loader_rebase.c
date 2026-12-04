#include "loader_rebase.h"
static uint32_t read32(const uint8_t *p){return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void write32(uint8_t*p,uint32_t w){p[0]=w;p[1]=w>>8;p[2]=w>>16;p[3]=w>>24;}
int fpl_loader_rebase(void *out,uint32_t cap,const void*input,uint32_t n,uint32_t old,uint32_t base,const FplLoaderFixup*f,uint32_t count){
 uint8_t*d=out;const uint8_t*s=input;uint32_t i,j,delta=base-old,w,v;
 if(!d||!s||!n||n>cap||!old||!base||((old|base|n)&3)||base>UINT32_MAX-n||old>UINT32_MAX-n||(!f&&count))return 0;
 if((uintptr_t)d<(uintptr_t)s+n&&(uintptr_t)s<(uintptr_t)d+n)return 0;
 for(i=0;i<count;i++){
  if(f[i].offset>n-4||(f[i].offset&3)||f[i].movable>1)return 0;
  for(j=0;j<i;j++)if(f[j].offset==f[i].offset)return 0;
  w=read32(s+f[i].offset);
  switch(f[i].type){
  case 2:break;
  case 3:case 28:case 29:if(!f[i].movable)return 0;break;
  case 43:if((w&0x0ff00000)!=0x03000000)return 0;break;
  case 44:if((w&0x0ff00000)!=0x03400000)return 0;break;
  default:return 0;
  }
 }
 for(i=0;i<n;i++)d[i]=s[i];
 for(i=0;i<count;i++){
  if(!f[i].movable||f[i].type==3||f[i].type==28||f[i].type==29)continue;
  w=read32(d+f[i].offset);v=f[i].value+delta;
  if(f[i].type==2)w=v;
  else {v=f[i].type==43?v&65535:v>>16;w=(w&~0x000f0fff)|((v&0xf000)<<4)|(v&0xfff);}
  write32(d+f[i].offset,w);
 }
 return 1;
}
