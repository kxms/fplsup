#include "plugin.h"
static uint32_t rd(const uint8_t*p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int owned(const struct fpl_plugin_slot*s,uint32_t p){return p>=s->base&&p<s->base+s->bytes&&!(p&3);}
/* FPM1 header: magic/version/oldbase/imagebytes/fixups/entry/diag/reserved.
   Never re-use or free a retired image: task-exit ACK alone is not proof
   that the OS no longer executes its final instructions. */
int fpl_plugin_load(struct fpl_plugin_manager *manager, const struct fpl_usb_staging *staging)
{
 if(!staging || staging->state != 2)
  return -1;
 return fpl_plugin_load_image(manager, staging->data, staging->total);
}

int fpl_plugin_load_image(struct fpl_plugin_manager *m, const uint8_t *p, uint32_t total){
 if(!m||!p||!m->ops.allocate||!m->ops.address||!m->ops.publish||!m->ops.init||!m->ops.stop||!m->ops.quiesce||m->used>=FPL_PLUGIN_SLOTS)return -1;
 if(m->used&&m->slots[m->used-1].state!=4)return -1;
 if(total<32||rd(p)!=0x314d5046u||(rd(p+4)!=1&&rd(p+4)!=2)||rd(p+8)!=0x10000000u)return -2;
 uint32_t bytes=rd(p+12),count=rd(p+16),entry=rd(p+20),diag=rd(p+24),restart=rd(p+28);
 uint32_t version=rd(p+4);
 if(version==2&&(!restart||!m->ops.restart_config))return -2;
 if(restart&&(restart>=bytes||(restart&3)||restart==entry))return -2;
 if(bytes<128||bytes>FPL_USB_PLUGIN_MAX_BYTES||(bytes&3)||count>4096u||entry>=bytes||(entry&3)||diag>bytes-128||(diag&3)||total!=32+bytes+count*16)return -2;
 struct fpl_plugin_slot*s=&m->slots[m->used];s->bytes=bytes;s->state=1;s->version=version;
 s->image=m->ops.allocate(m->ops.ctx,bytes,s->desc);if(!s->image){s->state=0;return -3;}
 if(++m->load_generation==0)++m->load_generation;
 s->load_generation=m->load_generation;
 s->base=m->ops.address(m->ops.ctx,s->image);s->diag=s->base+diag;s->restart=restart?s->base+restart:0;m->used++; /* retain even failed allocations/relocations */
 if(s->base<0x40000000u||s->base>0x80000000u-bytes||(s->base&3)||!fpl_loader_rebase(s->image,bytes,p+32,bytes,0x10000000u,s->base,(const FplLoaderFixup*)(p+32+bytes),count)){s->state=5;s->error=3;return -3;}
 /* Read-only reference to the existing cold loader journal. Hot modules may
    verify pre-recorded destinations; this does not authorize journal edits. */
 s->api.journal=m->shutdown_journal;
 m->ops.publish(m->ops.ctx);int r=m->ops.init(m->ops.ctx,s->base+entry,&s->api,s->image,bytes,s->desc);
 if(!owned(s,s->api.stop_fn)||!owned(s,s->api.quiesce_fn)||!owned(s,s->api.stop_ctx)){s->state=5;s->error=4;return -4;}
 s->state=r==1?2:5;s->error=r==1?0:5;return r==1?0:-5;
}
static int plugin_stop(struct fpl_plugin_manager*m,int defer_quiesce){if(!m||!m->used)return 0;struct fpl_plugin_slot*s=&m->slots[m->used-1];if(s->state==4)return 0;if(s->state==FPL_PLUGIN_QUARANTINED||s->state==FPL_PLUGIN_RETIRING)return -1;if(!owned(s,s->api.stop_fn)||!owned(s,s->api.quiesce_fn)||!owned(s,s->api.stop_ctx))return -1;
 if(s->state!=3){s->state=3;m->ops.stop(m->ops.ctx,s->api.stop_fn,s->api.stop_ctx);if(defer_quiesce)return 1;}
 if(m->ops.quiesce(m->ops.ctx,s->api.quiesce_fn,s->api.stop_ctx)==1){s->state=4;return 0;}return 1;}
int fpl_plugin_stop(struct fpl_plugin_manager*m){return plugin_stop(m,0);}
int fpl_plugin_stop_step(struct fpl_plugin_manager*m){return plugin_stop(m,1);}
void fpl_plugin_status(struct fpl_plugin_manager*m,uint32_t out[4]){out[0]=m?m->used:0;out[1]=out[2]=out[3]=0;if(m&&m->used){struct fpl_plugin_slot*s=&m->slots[m->used-1];out[1]=s->state;out[2]=s->base;out[3]=s->error;}}

int fpl_plugin_restart(struct fpl_plugin_manager*m,struct fpl_usb_staging*staging){
 if(!m||!m->used)return -1;
 struct fpl_plugin_slot*s=&m->slots[m->used-1];
 if(s->state!=4||s->error||!s->restart||!owned(s,s->restart)||
    !owned(s,s->api.quiesce_fn)||!owned(s,s->api.stop_ctx))return -1;
 if(m->ops.quiesce(m->ops.ctx,s->api.quiesce_fn,s->api.stop_ctx)!=1)return -1;
 if(s->version==2){
  if(!staging||staging->state!=2||staging->total<8||
     staging->total>8+FPL_PLUGIN_RESTART_MAX||
     rd(staging->data)!=FPL_PLUGIN_RESTART_MAGIC||
     rd(staging->data+4)!=s->base)return -1;
  int accepted=m->ops.restart_config(m->ops.ctx,s->restart,s->api.stop_ctx,
                                    staging->data+8,staging->total-8);
  /* A restart request is consumed even if the module rejects its contents. */
  fpl_stage_abort(staging);
  if(accepted!=1)return -1;
 }else if(m->ops.quiesce(m->ops.ctx,s->restart,s->api.stop_ctx)!=1)return -1;
 s->state=2;
 return 0;
}

int fpl_plugin_start_owned_task(struct fpl_plugin_manager *manager,
                                const FplLoaderApi *api,
                                uint32_t entry, uint32_t context,
                                int (*start)(uint32_t, uint32_t))
{
    if (!manager || !manager->used || manager->used > FPL_PLUGIN_SLOTS || !start)
        return -1;
    struct fpl_plugin_slot *slot = &manager->slots[manager->used - 1];
    if (slot->state != 1 || api != &slot->api || slot->retirement_task ||
        !owned(slot, entry) || !owned(slot, context))
        return -1;
    /* A failed native start can still have created a task. Seal this slot
       against another attempt and leave it ineligible for retirement. */
    slot->retirement_task = UINT32_MAX;
    int task = start(entry, context);
    if (task > 0)
        slot->retirement_task = (uint32_t)task;
    return task;
}

#include "dng_loader_retirement.c"
