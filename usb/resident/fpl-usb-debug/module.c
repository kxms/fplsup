#include "boot_admission.h"
#include "transport.h"
#include "../fpl-usb-lifecycle/usb_lifecycle.h"
#include "boot_original.h"
#include "gui_snapshot.h"
#include "chain_host.h"
#include "boot_timing.h"
#include "boot_admission.h"
#ifdef FPL_RESIDENT_NATIVE_ZOOM_62K
#include "native_still.h"
struct fpl_native_zoom_shared native_zoom;
#if defined(FPL_RESIDENT_PHOTO_ZOOM) && !defined(FPL_PHOTO_HDR_ONLY)
#define FPL_LIVE_FOCAL
static _Atomic uintptr_t focal_policy;
#endif
#ifdef FPL_RESIDENT_NATIVE_ZOOM_RESUME
extern uint32_t aux_resident_native_restore_state(void);
#endif
#endif
#ifdef FPL_CONTINUOUS_DEBUG
#include "test_engine.h"
static struct fpl_test_engine test_engine;
static uint32_t test_mutex;
static _Atomic unsigned test_exit;
#endif
#include <stddef.h>
#ifdef FPL_RESIDENT_LUT_ICONS
#include "live_icon_state.h"
#endif
#ifdef FPL_RESIDENT_LUT_BOOT
#include "lut_boot.h"
#endif
extern int fpl_loader_task_start(void (*)(void *),void *);
#ifdef FPL_USB_EMBEDDED
#include "../fpl-device-hdr/ui_diag.h"
#define fpl_module_diag fpl_usb_debug_diag
#define fpl_module_init fpl_usb_debug_init
static uint32_t ui_diagnostic_snapshot[32];
extern _Atomic uint32_t fpl_hdr_diag[32] __asm__("fpl_module_diag");
static uint32_t hdr_diagnostic_snapshot[32];
#endif
_Atomic uint32_t fpl_module_diag[64]={0x444d4846u};
static struct fpl_usb_transport transport;

static FplUsbLifecycle life;
static uint32_t dma_desc[4],upload_desc[4];
static struct fpl_usb_staging staging;
static int upload_begin(void*c,uint32_t bytes,uint32_t crc){(void)c;
#ifdef FPL_CONTINUOUS_DEBUG
 if(fpl_test_upload_locked(&test_engine))return -1;
#endif
if(!bytes||bytes>2097152u||(staging.state==1||staging.state==4))return -1;
 if(!staging.data){((void*(*)(void*,uint32_t,uint32_t,uint32_t))0xc001d740u)(upload_desc,0,2097152u,0);uint32_t raw=((uint32_t(*)(void*))0xc001d7f0u)(upload_desc);if(raw<0x40000000u||raw>0x7fe00000u)return -1;staging.data=(uint8_t*)(uintptr_t)raw;staging.capacity=2097152u;}
 return fpl_stage_begin(&staging,bytes,crc);
}
static int upload_chunk(void*c,uint32_t at,const uint8_t*p,unsigned n){(void)c;return fpl_stage_chunk(&staging,at,p,n);}
static int upload_seal(void*c,uint32_t out[3]){(void)c;return fpl_stage_seal(&staging,out);}
static void upload_abort(void*c){(void)c;
#ifdef FPL_CONTINUOUS_DEBUG
 if(fpl_test_upload_locked(&test_engine))return;
#endif
 fpl_stage_abort(&staging);}

#ifdef FPL_RESIDENT_DISPLAY_HOOKS
extern void aux_resident_display_report(uint32_t out[8]);
extern void aux_resident_gui_entry(void);
#ifdef FPL_RESIDENT_LUT_BOOT
#ifndef FPL_BOOT_RECORD
#define FPL_BOOT_RECORD 0xc03d9bd8u
#endif
static uint32_t diagnostic_snapshot[54];
static uint32_t loader_entry_tick, loader_source;
#else
static uint32_t diagnostic_snapshot[40];
#endif
#else
static uint32_t diagnostic_snapshot[32];
#endif
static uint32_t gui_diagnostic_snapshot[FPL_GUI_PAGE_REPORT_WORDS];
#ifndef FPL_USB_EMBEDDED
static uint32_t native_raw_snapshot[40];
static uint32_t event_log[132]={0x31474c55u,1,0,0};
#ifdef FPL_RESIDENT_HDR_MENU
#ifdef FPL_RESIDENT_HDR_GEOMETRY
#include "hdr_geometry_report.h"
static uint32_t event_snapshot[132 + 32 + FPL_HDR_MENU_TIMING_WORDS +
                               4u + FPL_HDR_GEOMETRY_REPORT_WORDS
#ifdef FPL_RESIDENT_NATIVE_ZOOM_62K
                               + 48u
#endif
                               ];
_Static_assert(FPL_HDR_GEOMETRY_WINDOW_OFFSET == (132 + 32 + FPL_HDR_MENU_TIMING_WORDS) * 4u,
               "Unexpected USB geometry window offset");
#else
static uint32_t event_snapshot[132 + 32 + FPL_HDR_MENU_TIMING_WORDS];
#endif
#elif defined(FPL_RESIDENT_NATIVE_ZOOM_LCD)
static uint32_t event_snapshot[132 + 32 + 32 + 16];
#elif defined(FPL_RESIDENT_NATIVE_ZOOM_BOOT)
static uint32_t event_snapshot[132 + 32 + 32];
#else
static uint32_t event_snapshot[132 + 32];
#endif
static unsigned last_link=2,last_faults;
static void event(unsigned code,uint32_t detail){uint32_t seq=event_log[2]+1;event_log[2]=seq;unsigned at=4+4*((seq-1)&31);event_log[at]=seq;event_log[at+1]=((uint32_t(*)(void))0xc0029320u)()/1000u;event_log[at+2]=code;event_log[at+3]=detail;}
#else
#define event(code,detail) ((void)0)
#endif
static FplLoaderApi*loader_api;
#ifdef FPL_RESIDENT_HDR_BOOT
static struct fpl_plugin_manager hdr_plugins;
static const FplLoaderApi *hdr_observer_owner;
#endif
static struct fpl_plugin_manager plugins;
static struct fpl_chain_host chain_hosts[FPL_CHAIN_COUNT];
#ifdef FPL_RESIDENT_LUT_BOOT
static uint32_t chain_generation(uint32_t chain)
{
 if(chain>=FPL_CHAIN_COUNT)return 0;
 return atomic_load_explicit(&chain_hosts[chain].generation,memory_order_acquire);
}
struct fpl_chain_service fpl_chains={FPL_CHAIN_ABI,sizeof(struct fpl_chain_service),chain_generation};
#endif
#ifdef FPL_RESIDENT_HDR_MENU
#include "capture_modes.h"
extern const uint8_t fpl_card_hdr_menu_asset[], fpl_card_hdr_menu_asset_end[];
extern const uint8_t fpl_card_hdr_icons[], fpl_card_hdr_icons_end[];
static const char hdr_menu_name[] = "MV_fpL_HDRQuality";
static struct fpl_hdr_shared_selection hdr_menu_selection;
#ifdef FPL_RESIDENT_HDR_STRENGTH
atomic_uint fpl_hdr_strength_selected;
atomic_uint fpl_hdr_jpeg_quality_selected;
#ifdef FPL_RESIDENT_NATIVE_ZOOM_62K
#define HDR_MENU_ABI FPL_OWNED_TASK_HDR_PHOTO_ZOOM_MAGIC
#else
#define HDR_MENU_ABI FPL_OWNED_TASK_HDR_SETTINGS_MAGIC
#endif
#else
#define HDR_MENU_ABI FPL_OWNED_TASK_HDR_MENU_MAGIC
#endif
static uint32_t hdr_page_descriptor[4], hdr_page_address;
static uint32_t hdr_allocate_pages(uint32_t bytes);
static int hdr_release_pages(uint32_t address);
static int hdr_register_icons(uint32_t app);
static FplHdrMenuData hdr_menu_data = {
 .selection=&hdr_menu_selection,.asset=fpl_card_hdr_menu_asset,.menu_name=hdr_menu_name,
 .allocate_pages=hdr_allocate_pages,.release_pages=hdr_release_pages,
 .register_icons=hdr_register_icons,
#ifdef FPL_RESIDENT_HDR_STRENGTH
 .strength=&fpl_hdr_strength_selected,
 .jpeg_quality=&fpl_hdr_jpeg_quality_selected,
#endif
};
#endif
static void*plugin_alloc(void*c,uint32_t bytes,uint32_t desc[4]){(void)c;((void*(*)(void*,uint32_t,uint32_t,uint32_t))0xc001d740u)(desc,0,bytes,0);return (void*)(uintptr_t)((uint32_t(*)(void*))0xc001d7f0u)(desc);}
#ifdef FPL_RESIDENT_HDR_MENU
static int hdr_register_icons(uint32_t app)
{
    static bool attempted, ready;
    if (attempted)
        return ready;
    const uint32_t bytes = (uintptr_t)fpl_card_hdr_icons_end - (uintptr_t)fpl_card_hdr_icons;
    uintptr_t pack = (uintptr_t)fpl_card_hdr_icons;
    if (pack >= 0x44000000u && pack < 0x49000000u)
        pack += 0x80000000u;
    if ((pack & 3u) || pack < 0xc4000000u || !bytes || bytes > 32768u ||
        pack > 0xc8000000u - bytes || (app & 3u) || app < 0xc3000000u || app >= 0xc8000000u ||
        *(volatile const uint32_t *)(uintptr_t)0xc37b6b10u != app ||
        *(volatile const uint32_t *)(uintptr_t)0xc05e46b8u != 0xb086b500u)
        return 0;

    /* Use the same native image loader as fpSup. Its references remain in
       resident storage even if the display module is reclaimed. */
    attempted = true;
    ready = ((uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t))
             (uintptr_t)0xc05e46b9u)(app, (uint32_t)pack, bytes, 0) == 0;
    return ready;
}

static void hdr_free_page_descriptor(void)
{
 if(hdr_page_descriptor[0])
  ((void(*)(uint32_t*,uint32_t))0xc001d7a0u)(hdr_page_descriptor,2);
 for(unsigned i=0;i<4;++i)hdr_page_descriptor[i]=0;
}

static uint32_t hdr_allocate_pages(uint32_t bytes)
{
 if(hdr_page_address||!bytes||bytes>0x300000u)return 0;
 const uintptr_t address=(uintptr_t)plugin_alloc(0,bytes,hdr_page_descriptor);
 if((address&3u)||address<0x44000000u||address>0x49000000u-bytes){
  hdr_free_page_descriptor();
  return 0;
 }
 hdr_page_address=(uint32_t)address+0x80000000u;
 return hdr_page_address;
}

static int hdr_release_pages(uint32_t address)
{
 if(!address||address!=hdr_page_address)return 0;
 hdr_free_page_descriptor();
 hdr_page_address=0;
 return 1;
}
#endif
static uint32_t plugin_address(void*c,void*p){(void)c;return (uint32_t)(uintptr_t)p;}
static void publish(void);
static void plugin_publish(void*c){(void)c;publish();}
static int native_start_owned(uint32_t entry,uint32_t context){
 return fpl_loader_task_start((void(*)(void*))(uintptr_t)entry,(void*)(uintptr_t)context);
}
static int plugin_start_owned(const FplLoaderApi *api,uint32_t entry,uint32_t context){
 return fpl_plugin_start_owned_task(&plugins,api,entry,context,native_start_owned);
}
#include "observer_lifetime.h"
extern struct fpl_resident_observer fpl_resident_producer,fpl_resident_consumer,fpl_resident_stage2,fpl_resident_wait;

extern struct fpl_resident_observer fpl_resident_resize,fpl_resident_transfer,fpl_resident_encoder;
extern void fpl_resident_resize_entry(void),fpl_resident_transfer_entry(void),fpl_resident_encoder_entry(void);
extern void fpl_resident_producer_entry(void),fpl_resident_consumer_entry(void),fpl_resident_stage2_entry(void),fpl_resident_wait_entry(void);
extern struct fpl_resident_observer fpl_resident_index,fpl_resident_scope;
extern void fpl_resident_index_entry(void),fpl_resident_scope_plain_entry(void),fpl_resident_scope_output_entry(void);
extern struct fpl_resident_observer fpl_resident_still,fpl_resident_still_result,fpl_resident_writer;
extern void fpl_resident_still_entry(void),fpl_resident_still_result_entry(void),fpl_resident_writer_entry(void);
extern struct fpl_resident_observer fpl_resident_bayer_submit;
extern void fpl_resident_bayer_submit_entry(void);

static const FplLoaderApi *observer_owner;
#ifdef FPL_OBSERVER_LOCAL_CORE
uint32_t fpl_observer_owner_core=UINT32_MAX;
#endif
static struct fpl_resident_observer *const observer_state[12]={
 &fpl_resident_producer,&fpl_resident_consumer,&fpl_resident_stage2,&fpl_resident_wait,
 &fpl_resident_resize,&fpl_resident_transfer,&fpl_resident_encoder,
 &fpl_resident_index,&fpl_resident_scope,
 &fpl_resident_still,&fpl_resident_still_result,&fpl_resident_writer
};

static bool plugin_span(const struct fpl_plugin_slot *slot,uintptr_t p,unsigned bytes){
 return !(p&3u)&&bytes<=slot->bytes&&p>=slot->base&&p-slot->base<=slot->bytes-bytes;
}
static uint32_t usb_observer_abi;
extern uint32_t fpl_resident_observer_abi;
#ifdef FPL_RESIDENT_AUX_GATES
#include "aux_resident_registry.h"
#include "aux_resident_install.h"
#include "../aux/aux_resident_gate.h"
#ifndef FPL_AUX_JOURNAL_BYTES
#define FPL_AUX_JOURNAL_BYTES 0u
#endif
extern struct aux_resident_gate aux_resident_list_gate,aux_resident_hw_gate,
 aux_resident_converter_gate,aux_resident_context_gate;
extern void aux_resident_list_entry(void),aux_resident_hw_entry(void),
 aux_resident_converter_entry(void),aux_resident_context_entry(void);
static struct aux_resident_registry aux_registry={0,{
 &aux_resident_list_gate,&aux_resident_hw_gate,
 &aux_resident_converter_gate,&aux_resident_context_gate}};
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
extern struct aux_resident_gate aux_resident_picture_gate,aux_resident_touch_gate;
extern struct aux_resident_gate aux_resident_gui_gate;
static const struct fpl_display_gates display_gates={
 &aux_resident_picture_gate,&aux_resident_touch_gate,&aux_resident_gui_gate
};
extern void aux_resident_picture_entry(void),aux_resident_touch_entry(void),aux_resident_gui_entry(void);
static int plugin_register_display(const FplLoaderApi *,const uint32_t *,uint32_t *);
static int plugin_detach_display(const FplLoaderApi *);
static const char fpl_display_menu_name[]="MV_FPL_DisplayMode";
static const char fpl_display_flip_name[]="MV_FPL_ScreenFlip";
static const char fpl_display_tap_name[]="MV_FPL_TapZoom";
#endif
/* AUX ABI6 uses the same owner/stop machinery, four callbacks and four entries.
 * Enabled only in a resident build which installs permanent entries at boot. */
static int plugin_register_aux(const FplLoaderApi *api,const uint32_t *callbacks,
                               uint32_t *entries){
 if(observer_owner||!plugins.used)return 0;
 struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1];
 if(api!=&slot->api||slot->state!=1||
    !plugin_span(slot,(uintptr_t)callbacks,16)||
    !plugin_span(slot,(uintptr_t)entries,16))return 0;
 aux_resident_callback c[4];
 for(unsigned i=0;i<4;i++){
  /* ARM or Thumb code pointer; require at least one complete instruction. */
  uintptr_t p=callbacks[i]&~1u;
  if((!(callbacks[i]&1u)&&(p&3u))||p<slot->base||slot->bytes<4||p-slot->base>slot->bytes-4)return 0;
  c[i]=(aux_resident_callback)(uintptr_t)callbacks[i];
 }
#ifdef FPL_OBSERVER_LOCAL_CORE
 uint32_t core=fpl_observer_core();
 if(fpl_observer_owner_core!=UINT32_MAX&&fpl_observer_owner_core!=core)return 0;
 fpl_observer_owner_core=core;
#endif
 if(observer_owner)return 0;
 if(atomic_load_explicit(&aux_resident_entries_ready,memory_order_acquire)!=1 &&
    !aux_resident_install(plugins.shutdown_journal,FPL_AUX_JOURNAL_BYTES))return 0;
 if(!aux_resident_registry_open(&aux_registry,api,c))return 0;
 observer_owner=api;usb_observer_abi=FPL_RESIDENT_AUX_ABI;
 entries[0]=(uint32_t)(uintptr_t)aux_resident_list_entry;
 entries[1]=(uint32_t)(uintptr_t)aux_resident_hw_entry;
 entries[2]=(uint32_t)(uintptr_t)aux_resident_converter_entry;
 entries[3]=(uint32_t)(uintptr_t)aux_resident_context_entry;
 return 1;
}
#endif

/* USB and card capture clients use the same native observer chain. */
static int open_capture_chain(struct fpl_plugin_slot *slot,uint32_t abi,
                              const uint32_t *callbacks,uint32_t *entries,bool bayer)
{
 if(chain_hosts[FPL_CAPTURE].owner)return 0;
 const uint32_t targets[FPL_RESIDENT_OBSERVER_ENTRIES]={
  (uint32_t)(uintptr_t)fpl_resident_producer_entry,
  (uint32_t)(uintptr_t)fpl_resident_consumer_entry,
  (uint32_t)(uintptr_t)fpl_resident_stage2_entry,
  (uint32_t)(uintptr_t)fpl_resident_wait_entry,
  (uint32_t)(uintptr_t)fpl_resident_resize_entry,
  (uint32_t)(uintptr_t)fpl_resident_transfer_entry,
  (uint32_t)(uintptr_t)fpl_resident_encoder_entry,
  (uint32_t)(uintptr_t)fpl_resident_index_entry,
  (uint32_t)(uintptr_t)fpl_resident_scope_plain_entry,
  (uint32_t)(uintptr_t)fpl_resident_scope_output_entry,
  (uint32_t)(uintptr_t)fpl_resident_still_entry,
  (uint32_t)(uintptr_t)fpl_resident_still_result_entry,
  (uint32_t)(uintptr_t)fpl_resident_writer_entry
 };
 atomic_store_explicit(&fpl_resident_save_active,0,memory_order_release);
#ifdef FPL_OBSERVER_LOCAL_CORE
 uint32_t core=fpl_observer_core();
 if(fpl_observer_owner_core!=UINT32_MAX&&fpl_observer_owner_core!=core)return 0;
 fpl_observer_owner_core=core;
#endif
 fpl_resident_observer_abi=abi;
 fpl_resident_wait_admission=(int(*)(void))(uintptr_t)callbacks[12];
 for(unsigned i=0;i<12;i++)
  fpl_resident_observer_open(observer_state[i],(fpl_observer_callback)(uintptr_t)callbacks[i]);
 for(unsigned i=0;i<FPL_RESIDENT_OBSERVER_ENTRIES;i++)entries[i]=targets[i];
 if(bayer){
  fpl_resident_observer_open(&fpl_resident_bayer_submit,
    (fpl_observer_callback)(uintptr_t)callbacks[FPL_RESIDENT_OBSERVER_CALLBACKS]);
  entries[FPL_RESIDENT_OBSERVER_ENTRIES]=(uint32_t)(uintptr_t)fpl_resident_bayer_submit_entry;
 }
 fpl_chain_commit(&chain_hosts[FPL_CAPTURE],slot);
 return 1;
}

static int plugin_register_observers(const FplLoaderApi *api,uint32_t abi,
                                     const uint32_t callbacks[FPL_RESIDENT_OBSERVER_CALLBACKS],
                                     uint32_t entries[FPL_RESIDENT_OBSERVER_ENTRIES]){
#ifdef FPL_RESIDENT_AUX_GATES
 if(abi==FPL_RESIDENT_AUX_ABI)return plugin_register_aux(api,callbacks,entries);
#endif
#ifdef FPL_RESIDENT_HDR_BOOT
 if(hdr_observer_owner)return 0;
#endif
 if((abi!=FPL_RESIDENT_OBSERVER_ABI&&abi!=4u&&abi!=5u)||observer_owner||!plugins.used)return 0;
 struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1];
 unsigned callback_count=FPL_RESIDENT_OBSERVER_CALLBACKS+(abi==5u);
 unsigned entry_count=FPL_RESIDENT_OBSERVER_ENTRIES+(abi==5u);
 if(api!=&slot->api||slot->state!=1||!plugin_span(slot,(uintptr_t)callbacks,callback_count*4u)||
    !plugin_span(slot,(uintptr_t)entries,entry_count*4u))return 0;
 for(unsigned i=0;i<callback_count;i++)if(!plugin_span(slot,callbacks[i],4))return 0;
 if(!open_capture_chain(slot,abi,callbacks,entries,abi==5u))return 0;
 observer_owner=api;
 usb_observer_abi=abi;
 return 1;
}
static int plugin_detach_observers(const FplLoaderApi *api){
 if(!observer_owner)return 1;
 if(observer_owner!=api)return 0;
#ifdef FPL_OBSERVER_LOCAL_CORE
 if(fpl_observer_core()!=fpl_observer_owner_core)return 0;
#endif
 bool drained=true;
#ifdef FPL_RESIDENT_AUX_GATES
 if(usb_observer_abi==FPL_RESIDENT_AUX_ABI)
  drained=aux_resident_registry_close(&aux_registry,api);
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 else if(usb_observer_abi==FPL_RESIDENT_DISPLAY_ABI)
  drained=plugin_detach_display(api);
#endif
 else
#endif
 for(unsigned i=0;i<12;i++)if(!fpl_resident_observer_detach(observer_state[i]))drained=false;
 if(usb_observer_abi==5u&&!fpl_resident_observer_detach(&fpl_resident_bayer_submit))drained=false;
 if(drained){
  fpl_chain_release(chain_hosts,api);
  observer_owner=0;
  if(plugins.used){
   struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1];
   fpl_observer_retirement_ready(slot,api);
  }
 }
 return drained;
}
#ifdef FPL_RESIDENT_AUX_GATES
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
extern _Atomic uint32_t aux_resident_gui_pending;
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
extern _Atomic uint32_t fpl_fv_table[];
static int plugin_set_color_files(const FplLoaderApi *api,uint32_t enabled)
{
 if(!api||observer_owner!=api||usb_observer_abi!=FPL_RESIDENT_DISPLAY_ABI||
    enabled>1u||!atomic_load_explicit(&aux_resident_entries_ready,memory_order_acquire)||
    fpl_fv_table[0]!=0x56465346u||fpl_fv_table[1]!=1u||
    (fpl_fv_table[3]!=3u&&fpl_fv_table[3]!=4u))
  return 0;
 atomic_store_explicit(&fpl_fv_table[2],enabled?fpl_fv_table[3]:0u,memory_order_release);
 return 1;
}
#endif
static int plugin_request_display_gui(const FplLoaderApi *api)
{
 if(!api||observer_owner!=api||usb_observer_abi!=FPL_RESIDENT_DISPLAY_ABI)
  return 0;
 atomic_store_explicit(&aux_resident_gui_pending,1,memory_order_release);
 return 1;
}
static int plugin_register_display(const FplLoaderApi *api,const uint32_t *callbacks,
                                   uint32_t *entries){
 if(observer_owner||!plugins.used)return 0;
 struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1];
 if(api!=&slot->api||(slot->state!=1&&slot->state!=4)||
    !plugin_span(slot,(uintptr_t)entries,
                 FPL_RESIDENT_DISPLAY_CALLBACK_COUNT*sizeof *entries))return 0;
 /* A null callback list queries the resident-owned menu names without
    altering gate state. Older residents reject the null list. */
 if(!callbacks){
#ifdef FPL_RESIDENT_LUT_ICONS
  if(entries[0]==FPL_RESIDENT_DISPLAY_LUT_ICONS){
   entries[0]=(uint32_t)(uintptr_t)fpl_live_icon_state;
   entries[1]=sizeof fpl_live_icon_state;
   entries[2]=1u;
   return 1;
  }
#endif
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
  if(entries[0]==FPL_RESIDENT_DISPLAY_COLOR_FILES||entries[0]==FPL_RESIDENT_DISPLAY_LUT_RUNTIME){
   const int runtime=entries[0]==FPL_RESIDENT_DISPLAY_LUT_RUNTIME;
   if(!plugin_span(slot,(uintptr_t)entries,runtime?24:20))return 0;
   if(runtime)entries[5]=FPL_AUX_JOURNAL_BYTES;
   entries[3]=(uint32_t)(uintptr_t)fpl_display_tap_name;
   entries[4]=(uint32_t)(uintptr_t)plugin_set_color_files;
  }
#endif
#ifdef FPL_RESIDENT_LUT_BOOT
  if(entries[0]==0x34504c50u){
   if(!plugin_span(slot,(uintptr_t)entries,16))return 0;
   entries[0]=0x34504c50u;
   entries[1]=fpl_feature_policy(0x5a504154u); /* TAPZ */
   entries[2]=fpl_feature_policy(0x5a515344u); /* DSQZ */
   entries[3]=fpl_feature_policy(0x5a425948u); /* HYBZ */
#ifdef FPL_LIVE_FOCAL
   atomic_store_explicit(&focal_policy,entries[3],memory_order_release);
#endif
   return 1;
  }
  if(entries[0]==0x34524448u){
   entries[0]=fpl_feature_policy(0x34524448u);
   entries[1]=0x34524448u;
   return 1;
  }
  if(entries[0]==0x34504c46u){
   entries[0]=fpl_feature_policy(0x50494c46u);
   entries[1]=0x34504c46u;
   return 1;
  }
#endif
  if(entries[0]==FPL_RESIDENT_DISPLAY_TAP_NAME){
   if(!plugin_span(slot,(uintptr_t)entries,16))return 0;
   entries[3]=(uint32_t)(uintptr_t)fpl_display_tap_name;
  }
  entries[0]=(uint32_t)(uintptr_t)fpl_display_menu_name;
  entries[1]=(uint32_t)(uintptr_t)fpl_display_flip_name;
  entries[2]=(uint32_t)(uintptr_t)plugin_request_display_gui;
  return 1;
 }
 if(!plugin_span(slot,(uintptr_t)callbacks,
                 FPL_RESIDENT_DISPLAY_CALLBACK_COUNT*sizeof *callbacks))return 0;
 aux_resident_callback frame=(aux_resident_callback)(uintptr_t)callbacks[0];
 aux_resident_callback touch=(aux_resident_callback)(uintptr_t)callbacks[1];
 aux_resident_callback gui=(aux_resident_callback)(uintptr_t)callbacks[2];
 for(unsigned i=0;i<FPL_RESIDENT_DISPLAY_CALLBACK_COUNT;i++){
  uintptr_t p=callbacks[i]&~1u;
  if((!(callbacks[i]&1u)&&(p&3u))||p<slot->base||slot->bytes<4||p-slot->base>slot->bytes-4)return 0;
 }
#ifdef FPL_OBSERVER_LOCAL_CORE
 uint32_t core=fpl_observer_core();
 if(fpl_observer_owner_core!=UINT32_MAX&&fpl_observer_owner_core!=core)return 0;
 fpl_observer_owner_core=core;
#endif
 if(atomic_load_explicit(&aux_resident_entries_ready,memory_order_acquire)!=1 &&
    !aux_resident_install(plugins.shutdown_journal,FPL_AUX_JOURNAL_BYTES))return 0;
 if(!fpl_display_open(&chain_hosts[FPL_DISPLAY],slot,&display_gates,frame,touch,gui))return 0;
 observer_owner=api;usb_observer_abi=FPL_RESIDENT_DISPLAY_ABI;
 entries[0]=(uint32_t)(uintptr_t)aux_resident_picture_entry;
 entries[1]=(uint32_t)(uintptr_t)aux_resident_touch_entry;
 entries[2]=(uint32_t)(uintptr_t)aux_resident_gui_entry;
 return 1;
}
static int plugin_detach_display(const FplLoaderApi *api){
 if(observer_owner!=api){
  if(observer_owner||!plugins.used)return 0;
  struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1];
  return api==&slot->api&&slot->observer_retirement_ready&&!slot->retirement_task;
 }
#ifdef FPL_RESIDENT_COLOR_FILE_VIEWS
 if(atomic_load_explicit(&fpl_fv_table[2],memory_order_acquire))return 0;
#endif
 if(!fpl_display_close(chain_hosts,api,&display_gates))return 0;
#ifdef FPL_LIVE_FOCAL
 atomic_store_explicit(&focal_policy,0,memory_order_release);
#endif
 atomic_store_explicit(&aux_resident_gui_pending,0,memory_order_release);
 observer_owner=0;
 if(plugins.used){
  struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1];
  fpl_observer_retirement_ready(slot,api);
 }
 return 1;
}
#endif
#endif
static void bind_chain_api(struct fpl_plugin_slot *slot)
{
 FplLoaderApi *a=&slot->api;
 a->vtable=FPL_OWNED_TASK_API_MAGIC;
#ifdef FPL_RESIDENT_NATIVE_ZOOM_62K
 a->vtable=FPL_OWNED_TASK_ZOOM_62K_MAGIC;
 slot->owned_task_api.native_zoom=&native_zoom;
#endif
#ifdef FPL_RESIDENT_HDR_MENU
 a->vtable=HDR_MENU_ABI;
 slot->owned_task_api.hdr_menu=&hdr_menu_data;
#endif
}

static int plugin_init(void*c,uint32_t entry,FplLoaderApi*a,void*b,uint32_t n,uint32_t desc[4]){
 (void)c;
 struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1];
 bind_chain_api(slot);
 slot->owned_task_api.register_observers=(uint32_t)(uintptr_t)plugin_register_observers;
 slot->owned_task_api.detach_observers=(uint32_t)(uintptr_t)plugin_detach_observers;
 slot->owned_task_api.start_owned_task=(uint32_t)(uintptr_t)plugin_start_owned;
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 slot->owned_task_api.register_display=(uint32_t)(uintptr_t)plugin_register_display;
 slot->owned_task_api.detach_display=(uint32_t)(uintptr_t)plugin_detach_display;
 slot->owned_task_api.display_menu_name=fpl_display_menu_name;
#endif
 return ((int(*)(FplLoaderApi*,void*,uint32_t,uint32_t*))entry)(a,b,n,desc);
}
static void plugin_stop_call(void*c,uint32_t fn,uint32_t ctx){(void)c;((void(*)(void*))fn)((void*)(uintptr_t)ctx);}
static int plugin_quiesce(void*c,uint32_t fn,uint32_t ctx){(void)c;return ((int(*)(void*))fn)((void*)(uintptr_t)ctx);}
static int plugin_restart_config(void*c,uint32_t fn,uint32_t ctx,
                                 const uint8_t *config,uint32_t bytes){
 (void)c;
 return ((int(*)(void*,const uint8_t*,uint32_t))fn)((void*)(uintptr_t)ctx,config,bytes);
}
static int plugin_control(void*c,unsigned cmd,uint32_t out[4]){(void)c;
#ifdef FPL_CONTINUOUS_DEBUG
 if((cmd==15||cmd==28)&&(fpl_test_upload_locked(&test_engine)||test_engine.module_image)){fpl_plugin_status(&plugins,out);return -1;}
 if(cmd==16&&!fpl_test_drained(&test_engine)){atomic_store(&test_engine.command,1);fpl_plugin_status(&plugins,out);return -1;}
#endif
int r=0;if(cmd==15)r=fpl_plugin_load(&plugins,&staging);else if(cmd==16){
 if(plugins.used&&observer_owner==&plugins.slots[plugins.used-1].api){
  struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1];
  if(slot->state!=3){
   r=fpl_plugin_stop_step(&plugins);
  }else if(!slot->observer_stop_readback){
   /* Read the actual state words and reply before any exclusive access. */
   for(unsigned i=0;i<12;i++)
    (void)atomic_load_explicit(&observer_state[i]->lifetime.state,memory_order_acquire);
   slot->observer_stop_readback=1;
  }else{
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
   if(usb_observer_abi==FPL_RESIDENT_DISPLAY_ABI){
    /* The display module restores geometry on a later native frame. Keep
     * both permanent entries admitted until its quiescence callback says
     * restoration is complete; only then may it close the gates. */
    r=fpl_plugin_stop_step(&plugins);
    if(r==0&&slot->state==4&&observer_owner==&slot->api)
     (void)plugin_detach_observers(&slot->api);
   }else
#endif
   (void)plugin_detach_observers(&slot->api);
  }
  if(r==1)r=0; /* Acknowledge the stopping state while callbacks drain. */
 }else r=fpl_plugin_stop(&plugins);
}else if(cmd==28)r=fpl_plugin_restart(&plugins,&staging);fpl_plugin_status(&plugins,out);
 if(cmd==FPL_USB_PLUGIN_IDENTITY)out[3]=plugins.used?plugins.slots[plugins.used-1].load_generation:0;
 return r;}
#include "dng_allocator_ledger.c"
#include "dng_task_retirement.h"

struct plugin_retire_context { struct fpl_plugin_slot *slot; };
static struct dng_retirement plugin_retirement;

static bool retire_quiet(void *context){
 struct fpl_plugin_slot *slot=((struct plugin_retire_context*)context)->slot;
 return slot->state==4 && !slot->api.restore_failed &&
        dng_class0_descriptor_matches(slot->desc,slot->base,slot->bytes) &&
        plugin_quiesce(0,slot->api.quiesce_fn,slot->api.stop_ctx)==1;
}
static bool retire_dormant(void *context,uint32_t task){
 (void)context;return dng_task_is_dormant(&dng_fpl302_task_kernel,task);
}
static bool retire_delete(void *context,uint32_t task){
 (void)context;return dng_delete_dormant_task(&dng_fpl302_task_kernel,task);
}
static bool retire_absent(void *context,uint32_t task){
 (void)context;return dng_task_is_absent(&dng_fpl302_task_kernel,task);
}
static bool retire_references_clear(void *context){
 struct fpl_plugin_slot *slot=((struct plugin_retire_context*)context)->slot;
 /* The module quiescence callback attests that its native hooks were
    removed. Only the serialized loader owns its remaining references. */
 return !slot->api.restore_failed && !observer_owner &&
        slot->retirement_task==plugin_retirement.task;
}
static bool retire_read_words(void *context,uint32_t address,uint32_t words[4]){
 (void)context;
 if(address!=0xc30739d8u &&
    !(address>=0x40000000u && address<=0x7ffffff0u) &&
    !(address>=0xc3000000u && address<=0xc307fff0u))return false;
 const volatile uint32_t *source=(const volatile uint32_t*)(uintptr_t)address;
 for(unsigned i=0;i<4;i++)words[i]=source[i];
 return true;
}
static bool retire_snapshot(void *context,uint32_t image,struct dng_allocation_snapshot *out){
 return dng_class0_snapshot(image,retire_read_words,context,out);
}
static void retire_release_native(void *context){
 struct fpl_plugin_slot *slot=((struct plugin_retire_context*)context)->slot;
 ((void(*)(uint32_t*,uint32_t))0xc001d7a0u)(slot->desc,2);
}
static enum dng_image_release_result retire_release(void *context){
 struct fpl_plugin_slot *slot=((struct plugin_retire_context*)context)->slot;
 if(!dng_class0_descriptor_matches(slot->desc,slot->base,slot->bytes))return DNG_IMAGE_UNCHANGED;
 uint32_t guard[2];
 /* Reuse the native allocator's IRQ/FIQ critical-section convention.
    This protects against local task scheduling and interrupt writers. */
 ((void(*)(uint32_t*))0xc001cce0u)(guard);
 const struct dng_allocation_ops ops={retire_snapshot,retire_release_native};
 enum dng_image_release_result result=dng_release_checked(&ops,context,slot->base);
 ((void(*)(uint32_t*,uint32_t))0xc001cd18u)(guard,2);
 return result;
}
static int plugin_retire(void *context,uint32_t base,uint32_t generation,uint32_t out[4]){
 struct fpl_plugin_manager *manager=context;
 if(!manager->used || manager->used>FPL_PLUGIN_SLOTS)return -1;
 struct fpl_plugin_slot *slot=&manager->slots[manager->used-1];
 if(slot->base!=base || slot->load_generation!=generation ||
    (slot->state!=4 && slot->state!=FPL_PLUGIN_RETIRING))return -1;
 if(slot->observer_retirement_ready){
  struct plugin_retire_context context={slot};
  if(!fpl_retire_observer(manager,base,generation,observer_owner,
                          retire_quiet,retire_release,&context))return -1;
  return plugin_control(manager,FPL_USB_PLUGIN_IDENTITY,out);
 }
 if(observer_owner==&slot->api)return -1;
 if(!slot->retirement_task)return -1;
 if(slot->state==4)plugin_retirement=(struct dng_retirement){0};
 struct plugin_retire_context ctx={slot};
 const struct dng_retirement_ops ops={
  retire_quiet,retire_dormant,retire_delete,retire_absent,retire_references_clear,retire_release
 };
 if(!dng_retire_loader_top(manager,base,generation,slot->retirement_task,
                           &plugin_retirement,&ops,&ctx))return -1;
 return plugin_control(manager,FPL_USB_PLUGIN_IDENTITY,out);
}
static int plugin_read(void*c,uint32_t at,uint8_t*out,unsigned n){(void)c;if(!plugins.used||!n||n>996)return -1;struct fpl_plugin_slot*s=&plugins.slots[plugins.used-1];if(s->state!=4||n>s->bytes||at>s->bytes-n)return -1;const volatile uint8_t*p=(const volatile uint8_t*)s->image+at;for(unsigned i=0;i<n;i++)out[i]=p[i];return 0;}
#if defined(FPL_RESIDENT_HDR_BOOT) || defined(FPL_RESIDENT_DISPLAY_BOOT)
static uint32_t debug_word(void *,uint32_t);
static uint8_t debug_byte(void *,uint32_t);
static bool start_card_chain(unsigned chain,struct fpl_plugin_manager *manager,
                             const uint8_t *image,const uint8_t *end)
{
 struct fpl_chain_host *host=&chain_hosts[chain];
 if(!fpl_chain_ready(host,manager->used,atomic_load(&transport.stop),staging.state))return false;
#ifdef FPL_RESIDENT_LUT_BOOT
 if(!fpl_lut_boot_finished())return false;
#endif
 uint32_t gui[32];
 fpl_gui_snapshot(debug_word,debug_byte,0,gui);
 bool fallback=false;
#if defined(FPL_RESIDENT_HDR_MENU) && defined(FPL_RESIDENT_LUT_BOOT)
 fallback=chain==FPL_DISPLAY && !gui[9] && fpl_lut_boot_active();
#endif
 if(!fpl_chain_gui_ready(gui,fallback))return false;
 /* An entry may have installed callbacks even on failure. Never retry. */
 host->attempted=true;
 return fpl_plugin_load_image(manager,image,(uintptr_t)end-(uintptr_t)image)==0;
}
#endif
#ifdef FPL_RESIDENT_HDR_BOOT
extern const uint8_t fpl_card_hdr_image[], fpl_card_hdr_image_end[];
#ifdef FPL_RESIDENT_HDR_GEOMETRY
extern struct fpl_resident_observer fpl_resident_geometry[FPL_HDR_RESIDENT_OBSERVERS];
extern void fpl_resident_geometry_begin_entry(void), fpl_resident_geometry_a_entry(void),
            fpl_resident_geometry_b_entry(void), fpl_resident_jpeg_quality_entry(void),
            fpl_resident_bayer_window_entry(void);
#ifdef FPL_RESIDENT_PHOTO_ZOOM
extern void fpl_resident_bayer_special_entry(void);
#endif
#endif

static int hdr_register_observers(const FplLoaderApi *api, uint32_t abi,
                                  const uint32_t *callbacks, uint32_t *entries)
{
#ifdef FPL_RESIDENT_HDR_GEOMETRY
 if(abi!=FPL_HDR_RESIDENT_ABI)return 0;
#else
 if(abi!=5u)return 0;
#endif
 if(hdr_observer_owner||(observer_owner
#ifdef FPL_RESIDENT_AUX_GATES
    &&usb_observer_abi<=5u
#endif
    )||!hdr_plugins.used)return 0;
 struct fpl_plugin_slot *slot=&hdr_plugins.slots[hdr_plugins.used-1];
#ifdef FPL_RESIDENT_HDR_GEOMETRY
 const unsigned extra=FPL_HDR_RESIDENT_OBSERVERS;
#else
 const unsigned extra=0;
#endif
 const unsigned callback_count=FPL_RESIDENT_OBSERVER_CALLBACKS+1u+extra;
 const unsigned entry_count=FPL_RESIDENT_OBSERVER_ENTRIES+1u+extra;
 if(api!=&slot->api||slot->state!=1||
    !plugin_span(slot,(uintptr_t)callbacks,callback_count*4u)||
    !plugin_span(slot,(uintptr_t)entries,entry_count*4u))return 0;
 for(unsigned i=0;i<callback_count;i++)
  if(!plugin_span(slot,callbacks[i],4))return 0;
 if(!open_capture_chain(slot,abi,callbacks,entries,true))return 0;
 hdr_observer_owner=api;
#ifdef FPL_RESIDENT_HDR_GEOMETRY
 void (*const geometry_entries[FPL_HDR_RESIDENT_OBSERVERS])(void)={
  fpl_resident_geometry_begin_entry,fpl_resident_geometry_a_entry,fpl_resident_geometry_b_entry,
  fpl_resident_jpeg_quality_entry, fpl_resident_bayer_window_entry,
#ifdef FPL_RESIDENT_PHOTO_ZOOM
  fpl_resident_bayer_special_entry,
#endif
 };
 for(unsigned i=0;i<FPL_HDR_RESIDENT_OBSERVERS;i++){
  fpl_resident_observer_open(&fpl_resident_geometry[i],
   (fpl_observer_callback)(uintptr_t)callbacks[FPL_RESIDENT_OBSERVER_CALLBACKS+1u+i]);
  entries[FPL_RESIDENT_OBSERVER_ENTRIES+1u+i]=(uint32_t)(uintptr_t)geometry_entries[i];
 }
#endif
 return 1;
}

static int hdr_detach_observers(const FplLoaderApi *api)
{
 if(!hdr_observer_owner)return 1;
 if(hdr_observer_owner!=api)return 0;
#ifdef FPL_OBSERVER_LOCAL_CORE
 if(fpl_observer_core()!=fpl_observer_owner_core)return 0;
#endif
 bool drained=true;
 for(unsigned i=0;i<12;i++)
  if(!fpl_resident_observer_detach(observer_state[i]))drained=false;
 if(!fpl_resident_observer_detach(&fpl_resident_bayer_submit))drained=false;
#ifdef FPL_RESIDENT_HDR_GEOMETRY
 for(unsigned i=0;i<FPL_HDR_RESIDENT_OBSERVERS;i++)
  if(!fpl_resident_observer_detach(&fpl_resident_geometry[i]))drained=false;
#endif
 if(drained){
  fpl_chain_release(chain_hosts,api);
  hdr_observer_owner=0;
  if(hdr_plugins.used){
   struct fpl_plugin_slot *slot=&hdr_plugins.slots[hdr_plugins.used-1];
   fpl_observer_retirement_ready(slot,api);
  }
 }
 return drained;
}

static int hdr_plugin_init(void *c, uint32_t entry, FplLoaderApi *a,
                           void *b, uint32_t n, uint32_t desc[4])
{
 (void)c;
 struct fpl_plugin_slot *slot=&hdr_plugins.slots[hdr_plugins.used-1];
 bind_chain_api(slot);
 slot->owned_task_api.register_observers=(uint32_t)(uintptr_t)hdr_register_observers;
 slot->owned_task_api.detach_observers=(uint32_t)(uintptr_t)hdr_detach_observers;
#if defined(FPL_RESIDENT_PHOTO_ZOOM) && defined(FPL_RESIDENT_LUT_BOOT)
 hdr_menu_data.curve_policy=fpl_feature_policy(0x34524448u);
 if(hdr_menu_data.curve_policy)a->vtable=FPL_HDR_V4_MAGIC;
#endif
 slot->owned_task_api.start_owned_task=0;
 return ((int(*)(FplLoaderApi*,void*,uint32_t,uint32_t*))entry)(a,b,n,desc);
}

static void start_card_hdr(void)
{
 if(!start_card_chain(FPL_CAPTURE,&hdr_plugins,fpl_card_hdr_image,fpl_card_hdr_image_end))return;
#ifdef FPL_RESIDENT_ZOOM_MENU
 /* The first display idle can precede capture-module admission. Reuse the
    native GUI event once so a saved On setting applies without turning the ring. */
 if(atomic_load_explicit(&native_zoom.armed,memory_order_acquire))
  atomic_store_explicit(&aux_resident_gui_pending,1u,memory_order_release);
#endif
}

static void stop_card_hdr(void)
{
 if(!hdr_plugins.used)return;
 struct fpl_plugin_slot *slot=&hdr_plugins.slots[hdr_plugins.used-1];
 if(slot->state==4)return;
 if(slot->state!=3){
  (void)fpl_plugin_stop_step(&hdr_plugins);
 }else if(!slot->observer_stop_readback){
  for(unsigned i=0;i<12;i++)
   (void)atomic_load_explicit(&observer_state[i]->lifetime.state,memory_order_acquire);
  (void)atomic_load_explicit(&fpl_resident_bayer_submit.lifetime.state,memory_order_acquire);
#ifdef FPL_RESIDENT_HDR_GEOMETRY
  for(unsigned i=0;i<FPL_HDR_RESIDENT_OBSERVERS;i++)
   (void)atomic_load_explicit(&fpl_resident_geometry[i].lifetime.state,memory_order_acquire);
#endif
  slot->observer_stop_readback=1;
 }else{
  (void)hdr_detach_observers(&slot->api);
  if(!hdr_observer_owner)(void)fpl_plugin_stop_step(&hdr_plugins);
 }
}
#endif

static _Atomic unsigned only_display_pending;
static int service_drained(void*p){
 uint32_t out[4];fpl_plugin_status(&plugins,out);
 uint32_t blocked=(!fpl_usb_transport_drained(p))|((out[0]&&out[1]!=4u)<<1);
#ifdef FPL_RESIDENT_HDR_BOOT
 blocked|=(hdr_plugins.used&&hdr_plugins.slots[hdr_plugins.used-1].state!=4u)<<2;
#endif
#ifdef FPL_CONTINUOUS_DEBUG
 blocked|=(!atomic_load(&test_exit))<<3;
#endif
 if(atomic_load_explicit(&transport.stop,memory_order_acquire)){
  atomic_store_explicit(&only_display_pending,blocked==2u,memory_order_release);
 }
 return blocked==0u;
}
/* 0 pending, 1 development transport, 2 stock USB. */
static unsigned patched;
#if !defined(FPL_RESIDENT_LUT_BOOT) && !defined(FPL_CONTINUOUS_DEBUG)
#include "usb_policy.h"
/* Standalone builds have no v4 file service. Read once after restoration. */
static unsigned standalone_usb_choice(void)
{
 static unsigned choice;
 if(choice)return choice;
 static _Alignas(8) uint32_t object[64];
 uint8_t data[5]; uint32_t got=0;
 choice=2;
 uintptr_t manager=((uintptr_t(*)(void))0xc04408b8u)();
 if(!manager)return choice;
 uintptr_t volume=((uintptr_t(*)(uintptr_t,unsigned))0xc04408f8u)(manager,0);
 if(!volume)return choice;
 ((void(*)(void*,uintptr_t))0xc03660a8u)(object,volume);
 if(((unsigned(*)(void*,const char*,unsigned))0xc03661c8u)(object,"\\FPLUSB.CFG",1)){
  if(((unsigned(*)(void*,void*,unsigned,unsigned*))0xc0366278u)(object,data,sizeof data,&got)
     && fpl_usb_opt_in(data,got))choice=1;
  ((void(*)(void*))0xc0366238u)(object);
 }
 ((void(*)(void*,unsigned))0xc03660e8u)(object,2);
 return choice;
}
#endif
static const uint32_t sites[]={0xc0d03a24u,0xc003178cu,0xc01e3f84u};
static const uint32_t originals[]={0x01010603u,0xeb129893u,0x4628d01eu};
static const uint32_t replacements[]={0xffffff03u,0xe3a00000u,0x4628e01eu};
static uint32_t word(uint32_t a){return *(volatile uint32_t*)(uintptr_t)a;}
#ifdef FPL_RESIDENT_NATIVE_ZOOM_LCD
/* PowerOffMgr serializes this callback. The short critical sections also keep
 * stop claims/depth coherent with another native stop requester. No lock is
 * held while waiting for the ordinary worker/GUI to drain. */
static _Atomic unsigned early_depth,stop_claimed;
static uint32_t poff_enter(void){return ((uint32_t(*)(void))0xc000ec14u)();}
static void poff_leave(uint32_t mask){((void(*)(uint32_t))0xc000ec24u)(mask);}
static void owned_poweroff_stop(void *ctx){
 if(ctx!=&life)return;
 uint32_t mask=poff_enter();const bool first=!atomic_load(&stop_claimed);
 if(first)atomic_store(&stop_claimed,1u);poff_leave(mask);
 if(first)fpl_usb_lifecycle_stop(ctx);
 else {
  life.ops.request_stop(life.ops.ctx);
  if(!atomic_load(&early_depth))fpl_usb_lifecycle_resume(&life);
 }
}
static int owned_poweroff_quiesced(void *ctx){
 return ctx==&life && !atomic_load_explicit(&early_depth,memory_order_acquire) &&
        fpl_usb_lifecycle_confirm(ctx)==1;
}
/* No new task or event: advance close work only on the current original GUI
 * event that called the shared native display-stop preparation. */
extern uint32_t fpl_gui_stop_progress_call(uint32_t callback,uint32_t context);
static int poweroff_owner_step(void *context){
 if(context!=&transport || !atomic_load_explicit(&early_depth,memory_order_acquire))return 0;
 const uint32_t implementation=word(0xc3782aecu);
 if((implementation&3u) || implementation<0xc3000000u || implementation>0xc8000000u-4u)return 0;
 const uint32_t owner=word(implementation);
 if(!owner || owner!=((uint32_t(*)(void))0xc0016b0cu)())return 0;
 if(!plugins.used)return 0;
 const struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1u];
 if((slot->state!=2u && slot->state!=3u) || !plugin_span(slot,slot->diag,78u*4u) ||
    word(slot->diag+59u*4u)!=0x43304451u || word(slot->diag+73u*4u)!=0x35504753u)return 0;
 atomic_thread_fence(memory_order_acquire);
 const uint32_t callback=word(slot->diag+72u*4u);
 if((callback&3u) || !plugin_span(slot,callback,4u) ||
    !plugin_span(slot,slot->api.stop_ctx,4u) || slot->api.stop_ctx!=slot->diag)return 0;
 const uint32_t result=fpl_gui_stop_progress_call(callback,slot->api.stop_ctx);
 if(result==3u && atomic_load_explicit(&only_display_pending,memory_order_acquire) &&
    atomic_load_explicit(&aux_resident_gui_pending,memory_order_acquire))return 1;
 return 0;
}
void fpl_poweroff_prepare(uint32_t manager){
 if(manager!=0xc3075684u)return;
 uint32_t mask=poff_enter();const unsigned depth=atomic_load(&early_depth);
 atomic_store(&early_depth,depth+1u);poff_leave(mask);
 poweroff_owner_step(&transport); /* GUI owner may restore before worker STOP */
 owned_poweroff_stop(&life);
 mask=poff_enter();atomic_store(&early_depth,atomic_load(&early_depth)-1u);poff_leave(mask);
}
#endif
static uint32_t debug_word(void*c,uint32_t a){(void)c;return word(a);}
static uint8_t debug_byte(void*c,uint32_t a){(void)c;return *(volatile uint8_t*)(uintptr_t)a;}
static void publish(void){((void(*)(void))0xc000e91cu)();((void(*)(void))0xc000eabcu)();}
static bool restored(void){
 for(unsigned i=0;i<102;i++){
  const uint32_t actual=word(0xc03fa090u+4*i);
  if(actual!=boot_original[i])return false;
 }
 for(unsigned i=0;i<20;i++){
  const uint32_t actual=word(0xc03d9bb8u+4*i);
  if(actual!=echo_original[i])return false;
 }
 const uint32_t actual_slot=word(0xc0bd2544u);
 if(actual_slot!=0xc03d9bb8u)return false;
 return true;
}
static uint32_t now_ms(void){return ((uint32_t(*)(void))0xc0029320u)()/1000u;}
static void record_boot_phase(unsigned phase){
 if(!(atomic_load_explicit(&fpl_module_diag[16],memory_order_acquire)&(1u<<phase)))
  (void)fpl_boot_timing_mark(fpl_module_diag,phase,((uint32_t(*)(void))0xc0029320u)());
}
static void delay_ms(uint32_t n){int e=((int(*)(uint32_t))0xc01f5244u)(n);if(e){atomic_store(&fpl_module_diag[2],(uint32_t)e);fpl_usb_transport_request_stop(&transport);}}
static void exit_task(void){((void(*)(void))0xc01f52d4u)();}
#ifdef FPL_RESIDENT_LUT_BOOT
static void lut_boot_reader(void *context)
{
 fpl_lut_boot_prepare((uint32_t)(uintptr_t)context,fpl_observer_core());
 exit_task();
 for(;;)delay_ms(100);
}
#endif
static int refresh_diag(void*ctx){(void)ctx;uint32_t pending_usb[32],pending_gui[FPL_GUI_PAGE_REPORT_WORDS];
uint32_t timing_flags=atomic_load_explicit(&fpl_module_diag[16],memory_order_acquire);
#ifdef FPL_USB_EMBEDDED
 uint32_t pending_ui[32],pending_hdr[32];
#endif
for(unsigned i=0;i<32;i++)pending_usb[i]=atomic_load_explicit(&fpl_module_diag[i],memory_order_acquire);
pending_usb[16]=timing_flags;
 pending_usb[17]=loader_api?loader_api->restore_failed:0;
 pending_usb[18]=atomic_load(&life.timeout);pending_usb[19]=atomic_load(&life.state);pending_usb[20]=atomic_load(&life.rounds);pending_usb[21]=transport.last_error;
 pending_usb[22]=staging.state;pending_usb[31]=staging.received;
 pending_usb[23]=word(0x2100c720);pending_usb[24]=word(0xc31e1b48);pending_usb[25]=word(0xc31e1668);pending_usb[26]=word(0xc31e166c);pending_usb[27]=word(0xc31e1e38);pending_usb[28]=word(0xc31e1e44);pending_usb[29]=word(0x2100c82c);pending_usb[30]=word(0x2100c85c);fpl_gui_page_report(debug_word,debug_byte,0,pending_gui);
#ifdef FPL_USB_EMBEDDED
 if(fpl_ui_diag_snapshot((struct fpl_ui_diag_snapshot*)pending_ui))return -1;
 for(unsigned i=0;i<32;i++)pending_hdr[i]=atomic_load(&fpl_hdr_diag[i]);
#endif
 #ifndef FPL_USB_EMBEDDED
 native_raw_snapshot[0]=0x31574152u;native_raw_snapshot[1]=1;native_raw_snapshot[2]=word(0xc35cec68u);native_raw_snapshot[3]=word(0xc35cedf8u);
 for(unsigned i=0;i<18;i++){native_raw_snapshot[4+i]=word(0xc35cec70u+4*i);native_raw_snapshot[22+i]=word(0xc35cecbcu+4*i);}
 for(unsigned i=0;i<132;i++)event_snapshot[i]=event_log[i];
 for(unsigned i=132;i<sizeof event_snapshot/sizeof event_snapshot[0];i++)event_snapshot[i]=0;
 if(plugins.used){
  struct fpl_plugin_slot *slot=&plugins.slots[plugins.used-1];
  if(slot->state==2||slot->state==3||slot->state==4){
   for(unsigned i=0;i<32;i++)event_snapshot[132+i]=word(slot->diag+4*i);
#ifdef FPL_RESIDENT_HDR_MENU
   const uint32_t report_bytes=(32u+FPL_HDR_MENU_TIMING_WORDS)*4u;
   if(slot->diag>=slot->base && slot->bytes>=report_bytes &&
      slot->diag-slot->base<=slot->bytes-report_bytes && word(slot->diag+128u)==FPL_HDR_MENU_TIMING_MAGIC)
    for(unsigned i=0;i<FPL_HDR_MENU_TIMING_WORDS;i++)
     event_snapshot[164+i]=word(slot->diag+128u+4*i);
#endif
  }
 }
#if defined(FPL_RESIDENT_NATIVE_ZOOM_BOOT) && !defined(FPL_RESIDENT_HDR_MENU)
 if(hdr_plugins.used){
  const struct fpl_plugin_slot *zoom=&hdr_plugins.slots[hdr_plugins.used-1];
  if((zoom->state==2||zoom->state==3||zoom->state==4)&&plugin_span(zoom,zoom->diag,128u)&&
     word(zoom->diag+120u)==
#ifdef FPL_RESIDENT_NATIVE_ZOOM_62K
      FPL_NATIVE_ZOOM_62K_LIVE_DIAG
#else
      0x314d5a46u
#endif
      ){
   uint32_t *out=event_snapshot+164u;
   for(unsigned i=0;i<32u;i++)out[i]=word(zoom->diag+4u*i);
#ifdef FPL_RESIDENT_NATIVE_ZOOM_62K
   out[10]=atomic_load_explicit(&native_zoom.capture,memory_order_acquire);
   out[11]=atomic_load_explicit(&native_zoom.completed,memory_order_acquire);
   out[25]=atomic_load_explicit(&native_zoom.presented,memory_order_acquire);
   out[26]=atomic_load_explicit(&native_zoom.resumed,memory_order_acquire);
   out[27]=atomic_load_explicit(&native_zoom.resumed_origin,memory_order_relaxed);
#ifdef FPL_RESIDENT_NATIVE_ZOOM_RESUME
   out[6]=FPL_NATIVE_ZOOM_RESUME_REPORT;
   out[7]=atomic_load_explicit(&native_zoom.first_native_resume,memory_order_acquire);
   out[8]=atomic_load_explicit(&native_zoom.native_resume_count,memory_order_relaxed);
   out[20]=atomic_load_explicit(&native_zoom.native_resume_result,memory_order_relaxed);
   out[21]=aux_resident_native_restore_state();
#ifdef FPL_RESIDENT_NATIVE_ZOOM_LCD
   uint32_t *lcd=out+32u;
   lcd[0]=0x314c5a46u;
   const uint32_t begin=atomic_load_explicit(&native_zoom.lcd_sequence,memory_order_acquire);
   lcd[1]=begin;
   const _Atomic uint32_t *fields[]={
    &native_zoom.lcd_capture,&native_zoom.lcd_origin,&native_zoom.lcd_before_size,
    &native_zoom.lcd_before_origin,&native_zoom.lcd_after_size,&native_zoom.lcd_after_origin,
    &native_zoom.lcd_result,&native_zoom.lcd_return,&native_zoom.lcd_first_capture,
    &native_zoom.lcd_first_origin,&native_zoom.lcd_first_before,&native_zoom.lcd_first_after};
   if(!(begin&1u)){
    for(unsigned i=0;i<12u;i++)lcd[2u+i]=atomic_load_explicit(fields[i],memory_order_relaxed);
    atomic_thread_fence(memory_order_acquire);
    if(begin!=atomic_load_explicit(&native_zoom.lcd_sequence,memory_order_acquire))
     lcd[1]=1u;
   }
#ifdef FPL_RESIDENT_ZOOM_MENU
   lcd[14]=atomic_load_explicit(&native_zoom.settings,memory_order_acquire);
   lcd[15]=0x31535a46u; /* FZS1 */
#endif
#endif
#endif
#endif
  }
 }
#endif
#if defined(FPL_RESIDENT_NATIVE_ZOOM_62K) && defined(FPL_RESIDENT_HDR_GEOMETRY)
 if(hdr_plugins.used){
  const struct fpl_plugin_slot *slot=&hdr_plugins.slots[hdr_plugins.used-1];
  if((slot->state==2||slot->state==3||slot->state==4)&&plugin_span(slot,slot->diag,128u)&&
     word(slot->diag+120u)==0x364d5a46u){
   uint32_t *out=event_snapshot+FPL_HDR_PHOTO_ZOOM_WINDOW_OFFSET/4u;
   out[0]=0x444d4846u;out[1]=word(slot->diag+4u);out[2]=word(slot->diag+8u);
   out[3]=0x31444850u; /* PHD1: live settings and existing stage counters. */
   out[4]=atomic_load_explicit(&hdr_menu_selection.value,memory_order_acquire);
   out[5]=atomic_load_explicit(&fpl_hdr_strength_selected,memory_order_acquire);
   out[9]=atomic_load_explicit(&fpl_hdr_jpeg_quality_selected,memory_order_acquire);
   out[12]=word(slot->diag+3u*4u);
   out[13]=word(slot->diag+4u*4u);
   out[14]=word(slot->diag+5u*4u);
   out[15]=word(slot->diag+9u*4u);
   out[17]=word(slot->diag+10u*4u);
   out[18]=word(slot->diag+11u*4u);
   out[19]=word(slot->diag+12u*4u);
   out[22]=word(slot->diag+13u*4u);
   out[23]=word(slot->diag+14u*4u);
   out[24]=word(slot->diag+15u*4u);
   out[6]=FPL_NATIVE_ZOOM_RESUME_REPORT;
   out[7]=atomic_load_explicit(&native_zoom.first_native_resume,memory_order_acquire);
   out[8]=atomic_load_explicit(&native_zoom.native_resume_count,memory_order_relaxed);
   out[10]=atomic_load_explicit(&native_zoom.capture,memory_order_acquire);
   out[11]=atomic_load_explicit(&native_zoom.completed,memory_order_acquire);
   out[20]=atomic_load_explicit(&native_zoom.native_resume_result,memory_order_relaxed);
   out[21]=aux_resident_native_restore_state();
   out[25]=atomic_load_explicit(&native_zoom.presented,memory_order_acquire);
   out[26]=atomic_load_explicit(&native_zoom.resumed,memory_order_acquire);
   out[27]=atomic_load_explicit(&native_zoom.resumed_origin,memory_order_relaxed);
   out[30]=0x364d5a46u;
   uint32_t *lcd=out+32u;
   lcd[0]=0x314c5a46u;
   const uint32_t begin=atomic_load_explicit(&native_zoom.lcd_sequence,memory_order_acquire);
   lcd[1]=begin;
   const _Atomic uint32_t *fields[]={
    &native_zoom.lcd_capture,&native_zoom.lcd_origin,&native_zoom.lcd_before_size,
    &native_zoom.lcd_before_origin,&native_zoom.lcd_after_size,&native_zoom.lcd_after_origin,
    &native_zoom.lcd_result,&native_zoom.lcd_return,&native_zoom.lcd_first_capture,
    &native_zoom.lcd_first_origin,&native_zoom.lcd_first_before,&native_zoom.lcd_first_after};
   if(!(begin&1u)){
    for(unsigned i=0;i<12u;i++)lcd[2u+i]=atomic_load_explicit(fields[i],memory_order_relaxed);
    atomic_thread_fence(memory_order_acquire);
    if(begin!=atomic_load_explicit(&native_zoom.lcd_sequence,memory_order_acquire))lcd[1]=1u;
   }
   lcd[14]=atomic_load_explicit(&native_zoom.settings,memory_order_acquire);
   lcd[15]=0x31535a46u;
  }
 }
#endif
#ifdef FPL_RESIDENT_HDR_GEOMETRY
 if(hdr_plugins.used){
  const struct fpl_plugin_slot *slot=&hdr_plugins.slots[hdr_plugins.used-1];
  uint32_t *out=event_snapshot+FPL_HDR_GEOMETRY_WINDOW_OFFSET/4u;
  const unsigned words=32u+FPL_HDR_GEOMETRY_REPORT_WORDS;
  if((slot->state==2||slot->state==3||slot->state==4)&&plugin_span(slot,slot->diag,words*4u)){
   const volatile uint32_t *diag=(const volatile uint32_t *)(uintptr_t)slot->diag;
   for(unsigned i=0;i<4u;i++)out[i]=diag[i];
   const _Atomic uint32_t *phase=(const _Atomic uint32_t *)(uintptr_t)(slot->diag+34u*4u);
   const _Atomic uint32_t *publication=(const _Atomic uint32_t *)(uintptr_t)
    (slot->diag+(32u+FPL_HDR_GEOMETRY_REPORT_WORDS-1u)*4u);
   uint32_t begin=atomic_load_explicit(publication,memory_order_acquire);
   uint32_t published=atomic_load_explicit(phase,memory_order_relaxed);
   out[4]=diag[32];
   out[5]=diag[33];
   out[6]=published;
   if(!(begin&1u)&&published==FPL_GEOMETRY_SAVED){
    for(unsigned i=3;i<FPL_HDR_GEOMETRY_REPORT_WORDS-1u;i++)out[4+i]=diag[32+i];
    atomic_thread_fence(memory_order_acquire);
    if(atomic_load_explicit(publication,memory_order_relaxed)==begin)
     out[4+FPL_HDR_GEOMETRY_REPORT_WORDS-1u]=begin;
    else
     out[6]=FPL_GEOMETRY_READY;
   }else if(begin&1u){
    out[6]=FPL_GEOMETRY_READY;
   }
  }
 }
#endif
#endif
 for(unsigned i=0;i<FPL_GUI_PAGE_REPORT_WORDS;i++)gui_diagnostic_snapshot[i]=pending_gui[i];
 for(unsigned i=0;i<32;i++){diagnostic_snapshot[i]=pending_usb[i];
#ifdef FPL_USB_EMBEDDED
 ui_diagnostic_snapshot[i]=pending_ui[i];hdr_diagnostic_snapshot[i]=pending_hdr[i];
#endif
 }
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
 aux_resident_display_report(diagnostic_snapshot+32);
#endif
#ifdef FPL_RESIDENT_LUT_BOOT
 fpl_lut_boot_report(diagnostic_snapshot+40);
 diagnostic_snapshot[52]=loader_entry_tick;
 diagnostic_snapshot[53]=loader_source;
#endif
 return 0;}

#ifdef FPL_CONTINUOUS_DEBUG
static int test_lock(void*c){(void)c;return ((int(*)(uint32_t,uint32_t))0xc0016b54u)(test_mutex,0);}
static void test_unlock(void*c){(void)c;if(((int(*)(uint32_t))0xc0016be4u)(test_mutex))atomic_store(&transport.stop,1);}
static void test_release(void*c,void*p,uint32_t d[4]){(void)c;(void)p;((void(*)(uint32_t*,uint32_t))0xc001d7a0u)(d,2);}
static int test_init_code(void*c,uint32_t entry,struct fpl_test_module*m){(void)c;return ((int(*)(struct fpl_test_module*))entry)(m);}
static int test_step_code(void*c,uint32_t entry,uint32_t ctx,struct fpl_test_call*call){(void)c;return ((int(*)(void*,struct fpl_test_call*))entry)((void*)(uintptr_t)ctx,call);}
static int test_snapshot(void*c,uint8_t*out,uint32_t n){(void)c;if(n!=288)return -1;uint32_t words[72]={0};fpl_gui_snapshot(debug_word,debug_byte,0,words);words[32]=0x31574152;words[33]=1;
 for(unsigned i=0;i<18;i++){words[36+i]=word(0xc35cec70+4*i);words[54+i]=word(0xc35cecbc+4*i);}for(unsigned i=0;i<n;i++)out[i]=((uint8_t*)words)[i];return 0;}
static int test_upload_locked(void*c){(void)c;return fpl_test_upload_locked(&test_engine);}
static int test_command(void*c,unsigned cmd,const uint8_t*in,unsigned n,uint8_t*out,unsigned cap,unsigned*length){(void)c;
 if((cmd==26||cmd==22)&&plugins.used&&plugins.slots[plugins.used-1].state!=4)return -1;
 return fpl_test_command(&test_engine,cmd,in,n,out,cap,length);
}
void fpl_test_worker(void*p){if(p!=&test_engine){atomic_store(&transport.stop,1);return;}
 for(;;){atomic_store(&test_engine.connected,transport.io.admitted(transport.io.ctx)!=0);
  if(atomic_load(&transport.stop))atomic_store(&test_engine.command,1);
  fpl_test_tick(&test_engine);
  if(atomic_load(&transport.stop)&&fpl_test_drained(&test_engine)){atomic_store_explicit(&test_exit,1,memory_order_release);exit_task();for(;;)delay_ms(100);}
  delay_ms(1);
 }
}
extern void fpl_test_worker_entry(void*);
#endif

#ifdef FPL_RESIDENT_DISPLAY_BOOT
extern const uint8_t fpl_card_display_image[], fpl_card_display_image_end[];

static void start_card_display(void)
{
 (void)start_card_chain(FPL_DISPLAY,&plugins,fpl_card_display_image,fpl_card_display_image_end);
}
#endif

static int once(void *p){
 static struct fpl_boot_restore_gate restore_gate;
 /* Skip only boot and UI startup work on STOP. Same owner, cancellation,
    plugin stop order and all drain predicates as the normal path. */
 if(atomic_load_explicit(&transport.stop,memory_order_acquire))goto stop_work;
 if(!patched&&!atomic_load(&transport.stop)){
  if(!fpl_boot_restore_admit(&restore_gate,restored))return 0;
  record_boot_phase(FPL_BOOT_RESTORED);
#ifdef FPL_RESIDENT_LUT_BOOT
  if(fpl_lut_boot_request() &&
     fpl_loader_task_start(lut_boot_reader,(void *)(uintptr_t)plugins.shutdown_journal)<=0)
   fpl_lut_boot_task_failed();
#endif
#ifdef FPL_RESIDENT_DISPLAY_BOOT
  start_card_display();
#endif
#ifdef FPL_RESIDENT_HDR_BOOT
  start_card_hdr();
#endif
#ifndef FPL_CONTINUOUS_DEBUG
#ifdef FPL_RESIDENT_LUT_BOOT
  unsigned choice=fpl_usb_choice();
#else
  unsigned choice=standalone_usb_choice();
#endif
  if(!choice)return 0;
  if(choice==2u){patched=2;return 0;}
#endif
  /* A cable attached during boot may have already enumerated stock PTP.
     Do not take over its active bulk endpoints; wait for disconnect first. */
  if(word(0x2100c720u)&0x24u){atomic_store(&fpl_module_diag[5],11);return 0;}
  for(unsigned i=0;i<3;i++)if(word(sites[i])!=originals[i])return -2;
  for(unsigned i=0;i<
#ifdef FPL_USB_ENUM_ONLY
  1
#else
  3
#endif
  ;i++)*(volatile uint32_t*)(uintptr_t)sites[i]=replacements[i];
  publish();patched=1;record_boot_phase(FPL_BOOT_USB_PATCHED);event(1,0);atomic_store(&fpl_module_diag[6],1);
#ifdef FPL_GUI_PREP_PROBE
 extern void fpl_hdr_prepare_probe(void);
 fpl_hdr_prepare_probe();
#endif

 }
#ifdef FPL_RESIDENT_DISPLAY_BOOT
 if(patched)start_card_display();
#endif
#ifdef FPL_RESIDENT_HDR_BOOT
 if(patched)start_card_hdr();
#endif
#if defined(FPL_RESIDENT_ZOOM_MENU) && !defined(FPL_PHOTO_HDR_ONLY)
 if(!atomic_load_explicit(&transport.stop,memory_order_acquire))fpl_lut_boot_poll_zoom();
#endif
#ifdef FPL_UI_REGISTER_PROBE
 if(patched&&!atomic_load(&transport.stop)){extern void fpl_hdr_retry_install(void);fpl_hdr_retry_install();}
#endif
stop_work: ;
 int r=0;if(atomic_load(&transport.stop)){uint32_t out[4];(void)plugin_control(0,16,out);
#ifdef FPL_RESIDENT_HDR_BOOT
  stop_card_hdr();
#endif
 }
 if(patched!=1u){
  if(service_drained(p))atomic_store(&life.stop,1);
  return 0;
 }
#ifndef FPL_USB_EMBEDDED
 unsigned link=transport.io.admitted(transport.io.ctx)!=0;if(link!=last_link){event(link?2:3,transport.armed);last_link=link;}
 if(transport.faults!=last_faults){event(4,transport.last_error);last_faults=transport.faults;}
#endif
#ifdef FPL_USB_ENUM_ONLY
 if(atomic_load(&transport.stop))r=fpl_usb_transport_run_once(p);
#else
 r=fpl_usb_transport_run_once(p);
#endif
 if(transport.replies)record_boot_phase(FPL_BOOT_FIRST_REPLY);
 atomic_store(&fpl_module_diag[7],transport.stage);
 atomic_store(&fpl_module_diag[8],transport.replies);
 atomic_store(&fpl_module_diag[9],transport.faults);
 if(service_drained(p))atomic_store(&life.stop,1);
 return r;
}
#ifdef FPL_RESIDENT_PHOTO_ZOOM
#include "exposure_500.h"
#ifdef FPL_LIVE_FOCAL
#include "focal_presenter.h"
#endif
#endif

/* Retain allocations through OS reset. No GUI, photo, settings or file IO. */
int fpl_module_init(FplLoaderApi *api,void *base,uint32_t bytes,uint32_t *desc){
 (void)desc;atomic_store(&fpl_module_diag[1],1);
 if(!api||!base||!bytes||api->stop_fn||api->grace_fn)return 0;
 loader_api=api;
 if(fpl_usb_native_profile()){atomic_store(&fpl_module_diag[2],1);return 0;}
 for(unsigned i=0;i<3;i++)if(word(sites[i])!=originals[i]){atomic_store(&fpl_module_diag[2],2);return 0;}
#ifdef FPL_RESIDENT_LUT_BOOT
 loader_entry_tick=word(FPL_BOOT_RECORD+20u);
#ifdef FPL_BOOT_SOURCE
 loader_source=word(FPL_BOOT_SOURCE);
#endif
#endif
 record_boot_phase(FPL_BOOT_INIT);
 ((void*(*)(void*,uint32_t,uint32_t,uint32_t))0xc001d740u)(dma_desc,0,1088,0);
 uint32_t raw=((uint32_t(*)(void*))0xc001d7f0u)(dma_desc);
 if(raw<0x40000000u||raw>0x7ffffb80u){atomic_store(&fpl_module_diag[2],3);return 0;}
 uint32_t cpu=(raw+63u)&~63u;
 if(fpl_usb_transport_init(&transport,fpl_usb_native_io(),(void*)(uintptr_t)cpu,cpu,1024))return 0;
 atomic_store(&fpl_module_diag[3],cpu);atomic_store(&fpl_module_diag[13],(uint32_t)(uintptr_t)base);
 uint32_t snapshot=(uint32_t)(uintptr_t)diagnostic_snapshot,owned=(uint32_t)(uintptr_t)base;
 if(snapshot<owned||sizeof diagnostic_snapshot>bytes||snapshot-owned>bytes-sizeof diagnostic_snapshot)return 0;
 if(fpl_usb_window_add(&transport,snapshot,sizeof diagnostic_snapshot,diagnostic_snapshot))return 0;
 snapshot=(uint32_t)(uintptr_t)gui_diagnostic_snapshot;
 if(snapshot<owned||sizeof gui_diagnostic_snapshot>bytes||snapshot-owned>bytes-sizeof gui_diagnostic_snapshot)return 0;
 if(fpl_usb_window_add(&transport,snapshot,sizeof gui_diagnostic_snapshot,gui_diagnostic_snapshot))return 0;
 #ifdef FPL_USB_EMBEDDED
 uint32_t extra[2]={(uint32_t)(uintptr_t)ui_diagnostic_snapshot,(uint32_t)(uintptr_t)hdr_diagnostic_snapshot};
 for(unsigned i=0;i<2;i++){
  if(extra[i]<owned||128>bytes||extra[i]-owned>bytes-128)return 0;
  if(fpl_usb_window_add(&transport,extra[i],128,(void*)(uintptr_t)extra[i]))return 0;
 }
#endif
 #ifndef FPL_USB_EMBEDDED
 uint32_t extra[2]={(uint32_t)(uintptr_t)native_raw_snapshot,(uint32_t)(uintptr_t)event_snapshot};
 uint32_t lengths[2]={sizeof native_raw_snapshot,sizeof event_snapshot};
 for(unsigned i=0;i<2;i++)if(extra[i]<owned||lengths[i]>bytes||extra[i]-owned>bytes-lengths[i]||fpl_usb_window_add(&transport,extra[i],lengths[i],(void*)(uintptr_t)extra[i]))return 0;
#endif
 plugins.ops=(struct fpl_plugin_ops){0,plugin_alloc,plugin_address,plugin_publish,plugin_init,plugin_stop_call,plugin_quiesce,plugin_restart_config};
 plugins.shutdown_journal=api->journal;
#ifdef FPL_RESIDENT_ZOOM_MENU
 atomic_init(&native_zoom.settings,FPL_ZOOM_DEFAULT);
#endif
#ifdef FPL_RESIDENT_HDR_MENU
 hdr_menu_data.asset_bytes=(uintptr_t)fpl_card_hdr_menu_asset_end-(uintptr_t)fpl_card_hdr_menu_asset;
 atomic_init(&hdr_menu_selection.value,0);
#ifdef FPL_RESIDENT_HDR_STRENGTH
 atomic_init(&fpl_hdr_strength_selected,0);
 atomic_init(&fpl_hdr_jpeg_quality_selected,0);
#endif
#endif
#ifdef FPL_RESIDENT_HDR_BOOT
 hdr_plugins.ops=(struct fpl_plugin_ops){0,plugin_alloc,plugin_address,plugin_publish,hdr_plugin_init,plugin_stop_call,plugin_quiesce,plugin_restart_config};
 hdr_plugins.shutdown_journal=api->journal;
#endif
 transport.plugin_control=plugin_control;transport.plugin_ctx=&plugins;transport.plugin_read=plugin_read;transport.plugin_retire=plugin_retire;
 transport.upload=(struct fpl_usb_upload){0,upload_begin,upload_chunk,upload_seal,upload_abort};
 transport.refresh=refresh_diag;transport.refresh_ctx=&transport;
#ifdef FPL_CONTINUOUS_DEBUG
 uint32_t mutex_descriptor[5]={0,2,0,0,0};int mutex_id=((int(*)(const uint32_t*))0xc0016a34u)(mutex_descriptor);if(mutex_id<=0)return 0;test_mutex=(uint32_t)mutex_id;
 struct fpl_test_ops test_ops={0,plugin_alloc,plugin_address,test_release,plugin_publish,test_init_code,test_step_code,test_snapshot,test_lock,test_unlock};
 fpl_test_init(&test_engine,&test_ops,&staging,now_ms()^(uint32_t)(uintptr_t)base);
 transport.upload_locked=test_upload_locked;transport.test_command=test_command;transport.test_ctx=&test_engine;
 atomic_store(&test_exit,0);int test_id=fpl_loader_task_start(fpl_test_worker_entry,&test_engine);if(test_id<=0){atomic_store(&test_exit,1);return 0;}
 atomic_store(&fpl_module_diag[14],(uint32_t)test_id);
#endif
 FplUsbLifecycleOps ops={&transport,once,fpl_usb_transport_request_stop,service_drained,now_ms,delay_ms,fpl_loader_task_start,exit_task,publish};
 if(fpl_usb_lifecycle_start(&life,&ops,api)){
#ifdef FPL_CONTINUOUS_DEBUG
 atomic_store(&transport.stop,1);
#endif
atomic_store(&fpl_module_diag[2],4);return 0;}
#ifdef FPL_RESIDENT_NATIVE_ZOOM_LCD
 life.owner_step=poweroff_owner_step;
 api->stop_fn=(uint32_t)(uintptr_t)owned_poweroff_stop;
 api->quiesce_fn=(uint32_t)(uintptr_t)owned_poweroff_quiesced;
 publish();
#endif
#ifdef FPL_RESIDENT_PHOTO_ZOOM
 install_exposure_limits();
#ifdef FPL_LIVE_FOCAL
 install_focal_presenter();
#endif
#endif
 atomic_store(&fpl_module_diag[4],(uint32_t)life.task_id);atomic_store(&fpl_module_diag[1],6);return 1;
}

#ifdef FPL_USB_EMBEDDED
/* Private lifecycle header: the parent owns the shared loader callbacks.
   Parent must combine this drain with GUI/save drain before restoring sites. */
static FplLoaderApi private_api;
int fpl_usb_debug_start(void*base,uint32_t bytes){return fpl_usb_debug_init(&private_api,base,bytes,0);}
void fpl_usb_debug_request_stop(void){atomic_store(&life.stop,1);fpl_usb_transport_request_stop(&transport);}
void fpl_usb_debug_stop(void){fpl_usb_lifecycle_stop(&life);}
int fpl_usb_debug_drained(void){return fpl_usb_lifecycle_stopped(&life);}
int fpl_usb_debug_ready(void){return patched==1u;}
#endif
