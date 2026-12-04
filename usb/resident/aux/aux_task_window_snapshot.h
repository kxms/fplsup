#ifndef AUX_TASK_WINDOW_SNAPSHOT_H
#define AUX_TASK_WINDOW_SNAPSHOT_H
#include <stdint.h>
/* Caller must hold IRQ/FIQ exclusion on the verified single-A7 configuration.
 * Read-only observations, not an installer or authority to patch instructions. */
static inline uint32_t aux_task_window_row(uint32_t id,uint32_t current,uint32_t out[8])
{
 const volatile uint32_t *t=(const volatile uint32_t *)(uintptr_t)(0xc3000838u+id*132u);
 uint32_t state=((const volatile uint8_t *)t)[0x23];
 out[0]=id;out[1]=state;out[2]=t[30];out[3]=0;out[4]=0;out[5]=0;out[6]=t[29];out[7]=t[31];
 if(!state)return 0;
 if((uint32_t)(uintptr_t)t==current)return out[5]=1;
 if(state==8)return out[5]=2;
 if(state!=1&&state!=2)return out[5]=7;
 uint32_t sp=out[2];
 /* Only the native stack RAM region observed in the first live table probe. */
 if((sp&3u)||sp<0xc39e0000u||sp>0xc3b50000u-208u)return out[5]=3;
 const volatile uint32_t *frame=(const volatile uint32_t *)(uintptr_t)sp;
 uint32_t cpsr=frame[49],pc=frame[51],mode=cpsr&31u;
 out[3]=cpsr;out[4]=pc;
 if((mode!=0x10&&mode!=0x13&&mode!=0x1f)||
    (!((pc&~1u)>=0xc0000000u&&(pc&~1u)<0xc2f00000u)&&
     !((pc&~1u)>=0x40000000u&&(pc&~1u)<0x80000000u)))return out[5]=4;
 const uint32_t entries[4]={0xc0189720u,0xc0194c78u,0xc0149550u,0xc01b4f38u};
 for(unsigned i=0;i<4;i++)
  if((pc&~1u)>entries[i]&&(pc&~1u)<entries[i]+8u)return out[5]=6;
#ifdef FPL_RESIDENT_AUX_WAIT_INSTALL
 if((pc&~1u)>=0xc01f570cu&&(pc&~1u)<0xc01f5714u)return out[5]=6;
#endif
 return out[5]=5;
}

static inline uint32_t aux_task_window_current(void)
{
 const uint32_t current=*(const volatile uint32_t *)0xc3000098u;
 if(current<0xc3000838u+132u||current>0xc3000838u+500u*132u||
    (current-0xc3000838u)%132u||
    *(const volatile uint8_t *)(uintptr_t)(current+0x23u)!=1u)return 0;
 return current;
}

struct aux_task_window_result {
 uint32_t yielded, task, status;
};

/* Read while the single PE is IRQ/FIQ masked. An explicit kernel yield is
 * evidence about the saved execution state, not ownership of ISP buffers. */
static inline uint32_t aux_task_window_validate(uint32_t current,struct aux_task_window_result *result)
{
 *result=(struct aux_task_window_result){0};
 for(unsigned id=1;id<=500;id++){
  uint32_t row[8],status=aux_task_window_row(id,current,row);
  if(row[1]&&*(const volatile uint32_t *)(uintptr_t)(0xc3000838u+id*132u+8u)!=id){result->task=id;return 8;}
  if(status==3||status==4||status==6||status==7){
   result->task=id;result->status=status;return 9;
  }
  if(status==5){
   /* Limit initial deployment to witnessed explicit kernel yield returns.
    * Unknown exception/suspension paths must not be treated as equivalent. */
   const uint32_t waits[6]={0xc000408cu,0xc000bebcu,0xc00048dcu,
    0xc0009ddcu,0xc000716cu,0xc000c4d8u};
   int known=0;
   for(unsigned k=0;k<6;k++)if(row[4]==waits[k]&&!(row[3]&32u))known=1;
   if(id==1&&row[1]==1&&row[7]==0x74696e69u&&!(row[3]&32u)){
    uint32_t lr=*(const volatile uint32_t *)(uintptr_t)(row[2]+192u);
    int idle_loop=row[4]>=0xc00166b0u&&row[4]<0xc00166e0u;
    int mask_helper=row[4]>=0xc000ec14u&&row[4]<0xc000ec24u&&lr==0xc00166b4u;
    int unmask_helper=row[4]>=0xc000ec24u&&row[4]<0xc000ec3cu&&lr==0xc00166dcu;
    if((idle_loop&&(lr==0xc00166b4u||lr==0xc00166dcu))||mask_helper||unmask_helper)known=1;
   }
   if(!known){result->task=id;result->status=status;return 11;}
   result->yielded++;
  }
 }
 return 0;
}
#endif
