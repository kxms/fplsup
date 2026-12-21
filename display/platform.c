#include "runtime.h"
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
#include "../zoom/hybrid_zoom.h"
#include "../features/policy.h"
#endif

#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
enum { STATUS_LAYER_DIRECTIONS = 0x300000u };
static const uintptr_t status_origin_registers[] = {0x30190264u, 0x30190268u, 0x3019026cu};
/* fp L 3.02 stock driver's mode-7 output for the verified 1024x682
 * full-frame ARGB4444 descriptor with orientation 3. */
static const uint32_t status_rotated_origins[] = {0x000a8000u, 0x000aa7ffu, 0x000aa7ffu};

static uint32_t status_display_word(uintptr_t address)
{
    return *(volatile const uint32_t *)address;
}

bool fpl_display_status_origin_ready(void)
{
    return ((status_display_word(0x301902c0u) >> 24) & 15u) == 7u &&
           status_display_word(0x30190260u) == 512u &&
           status_display_word(0x30190280u) == 0x2b03ffu &&
           status_display_word(0x30190284u) == 0x602aau &&
           status_display_word(0x30190288u) == 0x10000400u &&
           status_display_word(0x3019028cu) == 0x10000400u;
}

static bool update_status_origins(uint32_t next)
{
    const uint32_t current = status_display_word(0x30190044u);
    const uint32_t from = current & STATUS_LAYER_DIRECTIONS;
    const uint32_t to = next & STATUS_LAYER_DIRECTIONS;
    if (from == to)
        return true;
    /* Both 180-degree modes reverse the picture vertically and use the
     * same status-layer origin. Horizontal Mirror changes only bit 12. */
    const uint32_t layer_mask = 0x332000u;
    const uint32_t rotated_status = 0x302000u;
    if ((current & layer_mask) != rotated_status && (next & layer_mask) != rotated_status)
        return true;
    if ((from && from != STATUS_LAYER_DIRECTIONS) || (to && to != STATUS_LAYER_DIRECTIONS))
        return false;
    const bool enable = to != 0;
    if (enable && !fpl_display_status_origin_ready())
        return true;
    uint32_t before[3];
    for (unsigned i = 0; i < 3; ++i) {
        before[i] = status_display_word(status_origin_registers[i]);
        if ((enable && before[i]) ||
            (!enable && before[i] && before[i] != status_rotated_origins[i]))
            return false;
    }
    for (unsigned i = 0; i < 3; ++i)
        *(volatile uint32_t *)status_origin_registers[i] = enable ? status_rotated_origins[i] : 0;
    __asm__ volatile("dmb sy" ::: "memory");
    for (unsigned i = 0; i < 3; ++i) {
        if (status_display_word(status_origin_registers[i]) != (enable ? status_rotated_origins[i] : 0)) {
            for (unsigned rollback = 0; rollback < 3; ++rollback)
                *(volatile uint32_t *)status_origin_registers[rollback] = before[rollback];
            __asm__ volatile("dmb sy" ::: "memory");
            return false;
        }
    }
    return true;
}
#endif

#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
enum { FOCAL_DIAG=40, FOCAL_MAGIC=0x34434f46u };
extern volatile uint32_t fpl_plugin_diag[];
static bool focal_value(const char *name,uint32_t *value)
{
    /* Same registered-integer lookup used by the menu and LUT manager.
     * Read only, on the GUI owner, without retaining a descriptor. */
    const uintptr_t app=*(const volatile uint32_t *)0xc37b6b10u;
    if((app&3u) || app<0x40000000u || (app>=0x80000000u && app<0xc0000000u) ||
       app>0xe0000000u-12u)return false;
    uintptr_t descriptor=0;
    if(((uint32_t (*)(uintptr_t,const char *,uintptr_t *))0xc05d8c69u)(app,name,&descriptor))
        return false;
    if((descriptor&3u) || descriptor<0x40000000u ||
       (descriptor>=0x80000000u && descriptor<0xc0000000u) ||
       descriptor>0xe0000000u-12u)return false;
    const volatile uint32_t *p=(const volatile uint32_t *)descriptor;
    if(p[0])return false;
    const uint32_t v=p[2];
    if(v!=p[2])return false;
    *value=v;return true;
}
static void focal_report(struct fpl_display_runtime *r,unsigned event,uint32_t optical)
{
    uint32_t sequence=fpl_plugin_diag[FOCAL_DIAG+1];
    fpl_plugin_diag[FOCAL_DIAG+1]=sequence+1u;
    atomic_thread_fence(memory_order_release);
    fpl_plugin_diag[FOCAL_DIAG]=FOCAL_MAGIC;
    fpl_plugin_diag[FOCAL_DIAG+2]=r->focal_owned |
        ((uint32_t)r->focal_native_valid<<1) |
        ((uint32_t)atomic_load(&r->focal_closing)<<2) |
        ((uint32_t)r->focal_reassert<<3);
    fpl_plugin_diag[FOCAL_DIAG+3]=event;
    fpl_plugin_diag[FOCAL_DIAG+4]=optical;
    fpl_plugin_diag[FOCAL_DIAG+5]=r->focal_native_value;
    fpl_plugin_diag[FOCAL_DIAG+6]=r->focal_native_type;
    fpl_plugin_diag[FOCAL_DIAG+7]=r->focal_last_value;
    fpl_plugin_diag[FOCAL_DIAG+8]=r->focal_acquires;
    fpl_plugin_diag[FOCAL_DIAG+9]=r->focal_restores;
    fpl_plugin_diag[FOCAL_DIAG+10]=r->focal_blocked;
    fpl_plugin_diag[53]=r->focal_observed_value;
    fpl_plugin_diag[54]=r->focal_observed_type;
    fpl_plugin_diag[55]=r->focal_confirmed;
    fpl_plugin_diag[56]=r->focal_overwrites;
    fpl_plugin_diag[57]=r->focal_lookup_failures;
    fpl_plugin_diag[58]=r->focal_send_attempts;
    atomic_thread_fence(memory_order_release);
    fpl_plugin_diag[FOCAL_DIAG+1]=sequence+2u;
}
static bool focal_publish(struct fpl_display_runtime *r,const char *name,uint32_t value,bool restoring){
 const bool closing=atomic_load_explicit(&r->focal_closing,memory_order_acquire);
 if(!restoring && closing){fpl_plugin_diag[70]++;return false;}
 if(restoring && closing)fpl_plugin_diag[68]++;
 else if(!restoring)fpl_plugin_diag[67]++;
 ((void (*)(uint32_t,const char *,uint32_t))0xc0590078u)(0,name,value);
 /* This counts an observed overlap, not an exact timestamp of the write. */
 if(!restoring && atomic_load_explicit(&r->focal_closing,memory_order_acquire))fpl_plugin_diag[69]++;
 return true;
}
void fpl_display_platform_zoom_focal(struct fpl_display_runtime *r,uint16_t percent,bool restoring)
{
    if(r->focal_busy)return;
    r->focal_busy=true;
    const bool closing=restoring || atomic_load_explicit(&r->focal_closing,memory_order_acquire);
    const uint32_t settings=atomic_load_explicit(&r->shared_zoom->settings,memory_order_acquire);
    bool want=!closing && (settings&FPL_ZOOM_ENABLED) && (settings&FPL_ZOOM_SHOW_COMBINED) &&
              atomic_load_explicit(&r->zoom_profile_valid,memory_order_acquire);
    if(!want && !r->focal_owned)goto done;
    if(*(const volatile uint32_t *)0xc0590078u!=0xe92d4070u ||
       *(const volatile uint32_t *)0xc06c3960u!=0xe92d4030u ||
       *(const volatile uint32_t *)0xc06c3900u!=0xe92d4070u)goto blocked;
    const volatile uint32_t *lens=(const volatile uint32_t *)FPL_HYBRID_ZOOM_LENS_STATUS;
    uint32_t optical=lens[0],wide=lens[1],tele=lens[2],value=0;
    const bool stable=optical && optical<=UINT16_MAX &&
                      optical==lens[0] && wide==lens[1] && tele==lens[2];
    if(stable){
        /* Save stock-formatted values before requesting a replacement.
         * The last valid pair remains available if lens telemetry disappears. */
        r->focal_native_value=((uint32_t (*)(const void *,uint32_t))0xc06c3960u)(0,optical);
        r->focal_native_type=((uint32_t (*)(const void *,uint32_t))0xc06c3900u)(0,r->focal_native_value);
        r->focal_native_valid=true;
    }
    /* The LCD submission can lag lens telemetry while the ring moves.
     * Use the same lens snapshot for both terms of the displayed length. */
#ifdef FPL_EXTERNAL_FEATURES
    if (!fpl_display_policies.zoom) want=false;
#endif
    bool valid=stable && wide && wide<tele && tele<=UINT16_MAX &&
               optical>=wide && optical<=tele;
    if (want && valid && fpl_display_policies.zoom) {
        uint16_t ratio;
        valid=fpl_display_policies.zoom(optical,wide,tele,settings,&ratio);
        if (valid) percent=fpl_hybrid_zoom_native_percent(ratio);
    }
    if (want && !valid && r->focal_owned && r->focal_misses<3u) {
        /* Reassert the last complete pair even if stock just overwrote it.
         * A disconnected lens must not leave a stale reading indefinitely. */
        r->focal_misses++;
        optical=r->focal_last_optical;
        percent=r->focal_last_percent;
        value=r->focal_last_value;
    } else {
        r->focal_misses=0;
        if (want && (!valid || !fpl_zoom_display_focal(optical,percent,settings,&value)))
            want=false;
    }
    if(!want){
        r->focal_reassert=false;
        if(!r->focal_owned)goto done;
        if(!r->focal_native_valid)goto blocked;
        (void)focal_publish(r,"LV_FocalLengthType",r->focal_native_type,true);
        (void)focal_publish(r,"LV_FocalLength",r->focal_native_value,true);
        r->focal_last_value=r->focal_native_value;
        r->focal_last_type=r->focal_native_type;
        r->focal_owned=false;r->focal_restores++;
        (void)focal_value("LV_FocalLength",&r->focal_observed_value);
        (void)focal_value("LV_FocalLengthType",&r->focal_observed_type);
        focal_report(r,closing?6u:3u,optical);
        goto done;
    }
    uint32_t observed=0,type=0;
    const bool readable=focal_value("LV_FocalLength",&observed) &&
                        focal_value("LV_FocalLengthType",&type);
    if(readable){
        r->focal_observed_value=observed;r->focal_observed_type=type;
    }else{
        r->focal_lookup_failures++;
        focal_report(r,7u,optical);
        goto done;
    }
    const bool changed=!r->focal_owned || value!=r->focal_last_value ||
                        optical!=r->focal_last_optical || percent!=r->focal_last_percent;
    if(changed){
        r->focal_send_attempts=0;r->focal_wait_idle=0;
    }
    if(!changed && observed==value && type==0u){
        if(r->focal_reassert){
            r->focal_confirmed++;
            r->focal_reassert=false;r->focal_send_attempts=0;r->focal_wait_idle=0;
            focal_report(r,8u,optical);
        }
        goto done;
    }
    if(!changed && r->focal_reassert){
        /* Give an asynchronous publication two existing idle turns to arrive.
         * Stop after three unacknowledged sends until lens/ratio changes. */
        if(++r->focal_wait_idle<2u)goto done;
        if(r->focal_send_attempts>=3u){
            focal_report(r,9u,optical);goto done;
        }
    }
    if(!changed && !r->focal_reassert)r->focal_overwrites++;
    if(!focal_publish(r,"LV_FocalLengthType",0u,false))goto done;
    if(!r->focal_owned)r->focal_acquires++;
    r->focal_owned=true;
    if(!focal_publish(r,"LV_FocalLength",value,false))goto done;
    r->focal_last_value=value;r->focal_last_type=0;
    r->focal_last_optical=optical;r->focal_last_percent=percent;
    r->focal_reassert=true;r->focal_wait_idle=0;r->focal_send_attempts++;
    /* Observe synchronous updates now; otherwise a later native idle confirms. */
    if(focal_value("LV_FocalLength",&observed) && focal_value("LV_FocalLengthType",&type)){
        r->focal_observed_value=observed;r->focal_observed_type=type;
        if(observed==value && type==0u){
            r->focal_reassert=false;r->focal_send_attempts=0;r->focal_confirmed++;
        }
    }
    focal_report(r,changed?1u:2u,optical);
    goto done;
blocked:
    r->focal_blocked++;
    focal_report(r,4u,0);
done:
    if(atomic_load_explicit(&r->focal_closing,memory_order_acquire) && !(fpl_plugin_diag[42]&4u))
        focal_report(r,r->focal_owned?10u:6u,r->focal_last_optical);
    r->focal_busy=false;
}

#endif

bool fpl_display_platform_hybrid_photo_profile(bool allow_hdr_dng)
{
    enum { SETTINGS_OBJECT = 0xc0055120u, GET_MODE = 0xc0055978u, GET_STILL_SIZE = 0xc0059398u,
           GET_STILL_QUALITY = 0xc00591d0u, GET_ASPECT = 0xc0059430u, GET_CROP = 0xc0060668u };
    const uint32_t getters[] = {GET_MODE, GET_STILL_SIZE, GET_STILL_QUALITY, GET_ASPECT, GET_CROP};
    uint32_t values[5];

    /* These native getters run only on the stock GUI callback, never on capture
     * or picture submission. Settings initialization can take locks. */
    if (*(const volatile uint32_t *)SETTINGS_OBJECT != 0xe92d4070u)
        return false;
    const void *settings = ((const void *(*)(void))SETTINGS_OBJECT)();
    if (!settings)
        return false;
    for (unsigned i = 0; i < sizeof getters / sizeof getters[0]; ++i) {
        const uintptr_t getter = getters[i];
        if (*(const volatile uint32_t *)getter != 0xe92d4030u)
            return false;
        values[i] = ((uint32_t (*)(const void *))getter)(settings);
    }
    return fpl_native_zoom_photo_hdr_profile(values[0],values[1],values[2],
                                             values[3],values[4],allow_hdr_dng);
}

bool fpl_display_platform_hybrid_62k_profile(void)
{
    return fpl_display_platform_hybrid_photo_profile(false);
}
#endif

#ifdef FPL_DISPLAY_HYBRID_ZOOM_EVENT
static int32_t wait_platform(uint32_t semaphore, int32_t timeout);
static int32_t signal_platform(uint32_t semaphore);

static bool lcd_picture_dispatch(const struct fpl_preview_reader *reader, uintptr_t dispatch,
                                 unsigned *reason,uint32_t *actual)
{
    *reason=0u;*actual=0u;
#define LCD_REJECT(code,val) do{*reason=(code);*actual=(uint32_t)(val);return false;}while(0)
    if(dispatch<0xc3000000u || dispatch>0xc8000000u-8u)LCD_REJECT(1u,dispatch);
    if(dispatch&3u)LCD_REJECT(2u,dispatch);
    const volatile uint32_t *object=(const volatile uint32_t *)dispatch;
    const uintptr_t state=object[1];
    const uint32_t kind=object[0];
    if(kind==3u)LCD_REJECT(3u,kind);
    if(state&3u)LCD_REJECT(4u,state);
    if(state<0xc3000000u || state>0xc8000000u-0x78u)LCD_REJECT(5u,state);
    const uint32_t active=*(const volatile uint32_t *)(state+0x50u);
    if(!active)LCD_REJECT(6u,active);
    struct fpl_preview_native_snapshot snapshot;
    uint8_t cache[1200];
    if(!fpl_preview_read_fp_l_frame_display(reader,dispatch,cache,sizeof cache,&snapshot))LCD_REJECT(7u,0u);
    const unsigned picture=fpl_native_picture_layer(snapshot.output_selector,snapshot.output_format);
    struct fpl_layer_route route;
    uint8_t panel,output;
    struct fpl_picture_geometry geometry;
    if(picture>=6u)LCD_REJECT(8u,picture);
    if(!fpl_decode_layer_route(snapshot.outputs,snapshot.mode_register,snapshot.remap,&route))LCD_REJECT(9u,snapshot.mode_register);
    if(!fpl_panel_output(&route,&panel))LCD_REJECT(10u,route.outputs);
    if(route.outputs!=panel)LCD_REJECT(11u,route.outputs);
    if(!fpl_layer_output(&route,picture,&output))LCD_REJECT(12u,picture);
    if(output!=panel)LCD_REJECT(13u,output);
    if(!(fpl_display_layer_gates(snapshot.global_control)&(1u<<picture)))LCD_REJECT(14u,snapshot.global_control);
    if(!fpl_preview_read_cached_picture(&snapshot,picture,&geometry))LCD_REJECT(15u,0u);
    if(geometry.rectangles[0].frame_width!=1620u)LCD_REJECT(16u,geometry.rectangles[0].frame_width);
    if(geometry.rectangles[0].frame_height!=1080u)LCD_REJECT(17u,geometry.rectangles[0].frame_height);
    if(geometry.rectangles[1].frame_width!=1024u)LCD_REJECT(18u,geometry.rectangles[1].frame_width);
    if(geometry.rectangles[1].frame_height!=682u)LCD_REJECT(19u,geometry.rectangles[1].frame_height);
#undef LCD_REJECT
    return true;
}

bool fpl_display_platform_submit_lcd_picture(struct fpl_display_runtime *runtime)
{
    const bool tracing=atomic_load_explicit(&runtime->stopping,memory_order_acquire);
    unsigned first_reason=255u,second_reason=255u;
#define SUBMIT_NOTE(code,val) fpl_lcd_submit_note(&runtime->lcd_submit,tracing,(code),(uint32_t)(val),first_reason,second_reason)
    /* No second release attempt over an unconfirmed failed release. */
    if(atomic_load_explicit(&runtime->lcd_submit.release_failed,memory_order_acquire)){
        SUBMIT_NOTE(36u,0u);return false;
    }
    SUBMIT_NOTE(2u,0u);
    const uintptr_t signatures[]={0xc02e8ee8u,0xc02ec0c8u,0xc02ec130u,0xc02ec374u,
                                  0xc02e8170u,0xc02e84f8u,0xc02e8518u};
    const uint32_t expected[]={0xe92d4010u,0xe92d4270u,0xe3a02002u,0xeb000371u,
                               0xe92d4010u,0xe92d4010u,0xe92d4010u};
    for(unsigned i=0;i<7u;i++){
        const uint32_t observed=*(const volatile uint32_t *)signatures[i];
        if(observed!=expected[i]){SUBMIT_NOTE(10u+i,observed);return false;}
    }
    SUBMIT_NOTE(3u,0u);
    const uintptr_t manager=((uintptr_t(*)(void))(uintptr_t)signatures[0])();
    if(manager!=0xc3426de0u){SUBMIT_NOTE(20u,manager);return false;}
    const uint32_t semaphore=*(const volatile uint32_t *)(manager+4u);
    SUBMIT_NOTE(4u,semaphore);
    const int32_t lock_result=wait_platform(semaphore,0);
    if(lock_result!=0){SUBMIT_NOTE(semaphore?21u:22u,lock_result);return false;}
    bool submitted=false;
    unsigned result_code=30u;
    uint32_t result_value;
    SUBMIT_NOTE(40u,0u);
    const uintptr_t dispatchers=((uintptr_t(*)(void))(uintptr_t)signatures[4])();
    result_value=(uint32_t)dispatchers;
    if(dispatchers==0xc3426d70u){
        SUBMIT_NOTE(41u,dispatchers);
        const uintptr_t first=((uintptr_t(*)(uintptr_t))(uintptr_t)signatures[5])(dispatchers);
        SUBMIT_NOTE(42u,dispatchers);
        const uintptr_t second=((uintptr_t(*)(uintptr_t))(uintptr_t)signatures[6])(dispatchers);
        SUBMIT_NOTE(6u,first);
        uint32_t first_value=0u,second_value=0u;
        const bool first_lcd=lcd_picture_dispatch(&runtime->controller.reader,first,&first_reason,&first_value);
        bool second_lcd=false;
        if(second!=first)second_lcd=lcd_picture_dispatch(&runtime->controller.reader,second,&second_reason,&second_value);
        else second_reason=20u;
        if(first_lcd!=second_lcd){
            SUBMIT_NOTE(7u,first_lcd?first:second);
            const int native_result=((int(*)(uintptr_t))(uintptr_t)signatures[1])(first_lcd?first:second);
            submitted=native_result==1;
            result_code=submitted?1u:34u;result_value=(uint32_t)native_result;
        }else{
            result_code=first_lcd?31u:second==first?33u:32u;
            result_value=first_value;
        }
    }
    /* Same single native release, including every post-acquire rejection.
     * A failed release is now observable and prevents a false quiescence. */
    SUBMIT_NOTE(result_code,result_value);
    SUBMIT_NOTE(8u,result_value);
    const int32_t release_result=signal_platform(semaphore);
    if(release_result!=0){
        atomic_store_explicit(&runtime->lcd_submit.release_failed,true,memory_order_release);
        result_code=35u;result_value=(uint32_t)release_result;submitted=false;
    }
    SUBMIT_NOTE(result_code,result_value);
#undef SUBMIT_NOTE
    /* Live receipt from the existing submission after releasing its lock. */
    if(!tracing && first_reason<=20u && second_reason<=20u)
        atomic_store_explicit(&runtime->lcd_submit.last_live,
            1024u|first_reason|(second_reason<<5)|(submitted?2048u:0u),memory_order_release);
    return submitted;
}
#endif

static bool read_platform(void *context, uint32_t address, void *data, size_t size)
{
    (void)context;
    if (!data || !size || size > UINT32_MAX || address > UINT32_MAX - size)
        return false;
    uint8_t *output = data;
    if (address >= 0x30190000u && address < 0x30190300u) {
        if ((address & 3u) || (size != 4 && size != 8) || address + size > 0x30190300u)
            return false;
        for (size_t i = 0; i < size; i += 4) {
            const uint32_t value = *(volatile const uint32_t *)(uintptr_t)(address + i);
            for (unsigned byte = 0; byte < 4; ++byte)
                output[i + byte] = (uint8_t)(value >> (8 * byte));
        }
        return true;
    }
    if (address < 0xc0000000u || address + size > 0xc8000000u)
        return false;
    const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)address;
    for (size_t i = 0; i < size; ++i)
        output[i] = source[i];
    return true;
}

static bool write_platform(void *context, uint32_t address, const void *data, size_t size)
{
    (void)context;
    if (!data || size != 4 || (address != 0x30190044u && address != 0xc376082cu))
        return false;
    const uint8_t *bytes = data;
    const uint32_t value = (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
                           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
    if (address == 0x30190044u && !update_status_origins(value))
        return false;
#endif
    *(volatile uint32_t *)(uintptr_t)address = value;
    __asm__ volatile("dmb sy" ::: "memory");
    return true;
}

static int32_t wait_platform(uint32_t semaphore, int32_t timeout)
{
    if (!semaphore || timeout != 0)
        return -1;
    return ((int32_t (*)(uint32_t, int32_t))(uintptr_t)0xc0016b54u)(semaphore, 0);
}

static int32_t signal_platform(uint32_t semaphore)
{
    if (!semaphore)
        return -1;
    return ((int32_t (*)(uint32_t))(uintptr_t)0xc0016be4u)(semaphore);
}

void fpl_display_platform_bind(struct fpl_display_runtime *runtime)
{
    if (!runtime)
        return;
    runtime->controller.reader = (struct fpl_preview_reader){NULL, read_platform};
    runtime->io_context = NULL;
    runtime->write = write_platform;
    runtime->wait = wait_platform;
    runtime->signal = signal_platform;
}

#ifdef FPL_DISPLAY_HYBRID_ZOOM_REFRESH
bool fpl_display_platform_refresh_picture(void)
{
    /* fp L 3.02 display manager and the picture arm of the factory refresh
     * already used by display_slots_platform.c. Call from an owned task
     * without holding the display lock. */
    const uintptr_t manager_fn = 0xc02e8ee8u, refresh_fn = 0xc02e97b0u;
    if (*(const uint32_t *)manager_fn != 0xe92d4010u ||
        *(const uint32_t *)refresh_fn != 0xe92d4030u ||
        *(const uint32_t *)(refresh_fn + 0x38u) != 0xebfffa60u)
        return false;
    const uintptr_t manager = ((uintptr_t (*)(void))manager_fn)();
    if (manager < 0xc0000000u || manager >= 0xc8000000u || (manager & 3u))
        return false;
    static const uint8_t picture[3] = {1, 0, 0};
    return ((uint32_t (*)(uintptr_t, const uint8_t *))refresh_fn)(manager, picture) == 1u;
}
#endif
