#include "chain_host.h"
#include "usb_policy.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <zlib.h>

static struct fpl_chain_host hosts[FPL_CHAIN_COUNT];
static struct aux_resident_gate picture = AUX_RESIDENT_GATE_INITIALIZER;
static struct aux_resident_gate touch = AUX_RESIDENT_GATE_INITIALIZER;
static struct aux_resident_gate gui = AUX_RESIDENT_GATE_INITIALIZER;
static struct fpl_display_gates gates = {&picture,&touch,&gui};
_Atomic uint32_t fpl_resident_save_active;
int (*fpl_resident_wait_admission)(void);
static int admit(void) { return 1; }
static uint32_t callback(const struct aux_resident_call *c) { return c->phase; }
static uint32_t generation(uint32_t chain) {
    return chain < FPL_CHAIN_COUNT ? atomic_load(&hosts[chain].generation) : 0;
}
struct fpl_chain_service fpl_chains = {FPL_CHAIN_ABI,sizeof fpl_chains,generation};
static void *published;
static int provide(const struct sl_svc *svc, uint32_t id, void *ptr) {
    assert(id == FPL_CHAIN_ID);
    if (published) return SL_CONFLICT;
    published = ptr;
    return SL_OK;
}
static void *find(const struct sl_svc *svc, uint32_t id) {
    return id == FPL_CHAIN_ID ? published : NULL;
}
static struct fpl_plugin_manager manager;
static uint8_t image[FPL_USB_PLUGIN_MAX_BYTES];
static void *allocate(void *ctx,uint32_t bytes,uint32_t desc[4]) { return image; }
static uint32_t address(void *ctx,void *p) { return 0x44000000; }
static void publish(void *ctx) {}
static void stop(void *ctx,uint32_t fn,uint32_t arg) {}
static int quiet(void *ctx,uint32_t fn,uint32_t arg) { return 1; }
static int restart(void *ctx,uint32_t fn,uint32_t arg,const uint8_t *p,uint32_t n) {
    return fpl_display_open(&hosts[FPL_DISPLAY],&manager.slots[0],&gates,callback,callback,callback);
}
static int init(void *ctx,uint32_t entry,FplLoaderApi *api,void *buf,uint32_t n,uint32_t desc[4]) {
    assert(api == &manager.slots[0].api && buf == image);
    api->stop_fn=api->stop_ctx=api->quiesce_fn=entry;
    return restart(ctx,0,0,NULL,0);
}
static bool yes(void *ctx) { return true; }
static bool busy(void *ctx) { return false; }
static enum dng_image_release_result release(void *ctx) { return DNG_IMAGE_FREED; }

int main(int argc,char **argv) {
    assert(argc==2);
    const uint8_t dev[]="DEV1", stock[]="PTP1";
    assert(fpl_usb_opt_in(dev,4));
    assert(!fpl_usb_opt_in(stock,4) && !fpl_usb_opt_in(NULL,-1));
    assert(!fpl_usb_opt_in(dev,3) && !fpl_usb_opt_in(dev,5));
    struct sl_svc registry={.provide=provide,.find=find};
    assert(fpl_publish_chains(&registry)==SL_OK);
    assert(fpl_publish_chains(&registry)==SL_CONFLICT);
    struct fpl_chain_service *svc=registry.find(&registry,FPL_CHAIN_ID);
    assert(svc && svc->version==1 && svc->bytes==sizeof *svc);
    struct fpl_chain_host boot={0};
    assert(!fpl_chain_ready(&boot,0,true,false));
    assert(!fpl_chain_ready(&boot,0,false,true));
    assert(fpl_chain_ready(&boot,0,false,false));
    assert(!fpl_chain_ready(&boot,1,false,false));
    assert(!fpl_chain_ready(&boot,0,false,false));
    uint32_t snapshot[32]={[21]=1};
    assert(!fpl_chain_gui_ready(snapshot,false) && fpl_chain_gui_ready(snapshot,true));
    snapshot[10]=1;
    assert(!fpl_chain_gui_ready(snapshot,true));
    snapshot[9]=1;
    assert(fpl_chain_gui_ready(snapshot,false));
    snapshot[2]=1;
    assert(!fpl_chain_gui_ready(snapshot,true));

    struct fpl_plugin_slot capture={.load_generation=12};
    fpl_chain_commit(&hosts[FPL_CAPTURE],&capture);
    fpl_resident_wait_admission=admit;
    atomic_store(&fpl_resident_save_active,1);
    assert(!fpl_display_open(&hosts[FPL_DISPLAY],&manager.slots[0],&gates,callback,callback,NULL));
    assert(!picture.callback && !touch.callback && !svc->generation(FPL_DISPLAY));

    FILE *file=fopen(argv[1],"rb");
    assert(file);
    uint8_t *src=malloc(1<<20), *staged=malloc(1<<20);
    assert(src && staged);
    unsigned n=fread(src,1,1<<20,file);
    assert(n>32 && feof(file));
    fclose(file);
    struct fpl_usb_staging s={.data=staged,.capacity=1<<20};
    manager.ops=(struct fpl_plugin_ops){NULL,allocate,address,publish,init,stop,quiet,restart};
    for(unsigned round=1;round<=2;round++) {
        assert(!fpl_stage_begin(&s,n,crc32(0,src,n)));
        for(unsigned i=0;i<n;i+=1000)
            assert(!fpl_stage_chunk(&s,i,src+i,n-i<1000?n-i:1000));
        uint32_t out[3];
        while(s.state!=2) assert(!fpl_stage_seal(&s,out));
        assert(!fpl_plugin_load(&manager,&s));
        assert(fpl_plugin_load(&manager,&s)<0);
        assert(svc->generation(FPL_DISPLAY)==round);
        struct fpl_plugin_slot *slot=&manager.slots[0];
        struct aux_resident_lease lease={0};
        assert(aux_resident_gate_begin(&picture,&lease));
        assert(!fpl_display_close(hosts,&capture.api,&gates));
        assert(fpl_plugin_stop_step(&manager)==1);
        assert(!fpl_display_close(hosts,&slot->api,&gates));
        assert(svc->generation(FPL_DISPLAY)==round);
        aux_resident_gate_end(&lease);
        assert(fpl_display_close(hosts,&slot->api,&gates));
        fpl_observer_retirement_ready(slot,&slot->api);
        assert(!fpl_plugin_stop_step(&manager));
        assert(!svc->generation(FPL_DISPLAY) && svc->generation(FPL_CAPTURE)==12);
        assert(fpl_resident_wait_admission==admit && atomic_load(&fpl_resident_save_active));
        uint32_t config[]={FPL_PLUGIN_RESTART_MAGIC,slot->base};
        struct fpl_usb_staging cfg={.data=(uint8_t*)config,.total=sizeof config,.state=2};
        assert(!fpl_plugin_restart(&manager,&cfg) && !cfg.state);
        assert(fpl_plugin_stop_step(&manager)==1);
        assert(fpl_display_close(hosts,&slot->api,&gates));
        fpl_observer_retirement_ready(slot,&slot->api);
        assert(!fpl_plugin_stop_step(&manager));
        assert(!fpl_retire_observer(&manager,slot->base,round+1,NULL,yes,release,NULL));
        assert(!fpl_retire_observer(&manager,slot->base,round,&slot->api,yes,release,NULL));
        assert(!fpl_retire_observer(&manager,slot->base,round,NULL,busy,release,NULL));
        assert(fpl_retire_observer(&manager,slot->base,round,NULL,yes,release,NULL));
        assert(!manager.used);
    }
    fpl_chain_release(hosts,&capture.api);
    assert(!fpl_resident_wait_admission && !atomic_load(&fpl_resident_save_active));
    free(src); free(staged);
    puts("PASS v4 registration, boot gates, display drain, capture isolation, USB load/restart/reclaim/reload");
}
