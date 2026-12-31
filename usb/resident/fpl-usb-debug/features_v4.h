#ifndef FPL_FEATURES_V4_H
#define FPL_FEATURES_V4_H
#include <stddef.h>
_Static_assert(offsetof(struct sl_svc,provide)==56 && offsetof(struct sl_svc,find)==60,
               "Feature service offsets changed");
extern uint32_t fpl_usb_crc(const uint8_t *,unsigned);

/* The SD reader owns discovery. No file operations on the GUI thread.
 * FPL302V1 modules are native code. Only use a trusted SD card. */
enum { FEATURE_LIMIT=32, FEATURE_BYTES=65536, FEATURE_TOTAL=262144 };
struct feature_slot {
    char path[48];
    uint32_t raw, policy;
};
static struct feature_slot features[FEATURE_LIMIT];
static unsigned feature_count;
static _Alignas(8) uint8_t dirent_buf[0x238];
static const char feature_dir[]="\\fpSup";

static unsigned feature_name(char *out,const uint8_t *entry)
{
    if (entry[0x218]&0x12) return 0;
    unsigned n=0;
    for (;n<40;n++) {
        unsigned c=entry[2*n]+256u*entry[2*n+1];
        if (!c) break;
        if (c<32 || c>126 || c=='/' || c=='\\' || c==':' || (!n && c=='.')) return 0;
        out[n]=(char)c;
    }
    if (n<5 || n>=40 || out[n-4]!='.' || (out[n-3]|32)!='b' ||
        (out[n-2]|32)!='i' || (out[n-1]|32)!='n') return 0;
    out[n]=0;
    return n;
}

/* fpl_usb_crc over whole words, four bits at a time. Uses only its arguments
 * and the stack, so it can run from either address of the resident. */
static __attribute__((noinline)) uint32_t feature_crc_words(const uint32_t *p,unsigned words,const uint32_t *table)
{
    uint32_t c=~0u;
    while (words--) {
        c^=*p++;
        c=(c>>4)^table[c&15]; c=(c>>4)^table[c&15];
        c=(c>>4)^table[c&15]; c=(c>>4)^table[c&15];
        c=(c>>4)^table[c&15]; c=(c>>4)^table[c&15];
        c=(c>>4)^table[c&15]; c=(c>>4)^table[c&15];
    }
    return ~c;
}

/* The resident's own address is not cached: each instruction comes from memory,
 * which made this check a whole second for a full card. Fetch the loop by the
 * cached address instead, as the features themselves are run after publish. */
static uint32_t feature_crc(const uint8_t *p,unsigned n)
{
    uint32_t table[16];
    for (unsigned i=0;i<16;i++) {
        uint32_t c=i;
        for (unsigned k=0;k<4;k++) c=(c>>1)^(0xedb88320u&-(c&1u));
        table[i]=c;
    }
    uintptr_t run=(uintptr_t)feature_crc_words;
    if (run>=0x40000000u && run<0x80000000u) run+=SL_ALIAS;
    return ((uint32_t (*)(const uint32_t *,unsigned,const uint32_t *))run)((const void *)p,n/4u,table);
}

static int valid_feature(const struct sl4_header *h,unsigned n)
{
    return n>=64 && n<=FEATURE_BYTES && !(n&3) && h->magic==SL4_MAGIC &&
        h->header_len==48 && h->file_len==n && h->block_size>=n &&
        h->block_size<=FEATURE_BYTES && !(h->block_size&63) &&
        h->entry_off>=49 && (h->entry_off&1) && h->entry_off<n-12 &&
        h->min_svc<=SL4_SVC_VERSION && h->flags==SL_F_CACHED_OK &&
        !h->dma_off && !h->dma_len && h->sup_id && h->sup_id!=SL_SMGR_ID &&
        h->sup_id!=SL_UI_ID && h->sup_id!=FPL_CHAIN_ID &&
        (!h->name_off || (h->name_off>=48 && h->name_off<n-12));
}

static int verified_feature(const uint8_t *p,unsigned n)
{
    const struct sl4_header *h=(const void *)p;
    if (!valid_feature(h,n)) return 0;
    const uint32_t *tail=(const void *)(p+n-12);
    if (tail[0]!=0x334c5046u || tail[1]!=0x31563230u ||
        (tail[2]!=feature_crc(p,n-4) && tail[2]!=fpl_usb_crc(p,n-4))) return 0;
    if (h->name_off) {
        unsigned i=h->name_off;
        while(i<n-12 && p[i]) i++;
        if(i==n-12) return 0;
    }
    return 1;
}

static void stage_features(struct sl_svc *svc)
{
    void *heap=fpl_v4_firmware_heap();
    if (!heap) return;
    uint32_t holder=0, total=0;
    ((void(*)(void*,unsigned))0xc0366b30u)(&holder,1);
    if (((unsigned(*)(void*,const char*))0xc0366ba8u)(&holder,feature_dir)) {
        for (unsigned scan=0;scan<512 && feature_count<FEATURE_LIMIT;scan++) {
            for(unsigned i=0;i<sizeof dirent_buf;i+=4)*(volatile uint32_t *)(void *)(dirent_buf+i)=0;
            if (!((unsigned(*)(void*,void*))0xc0366c10u)(&holder,dirent_buf)) break;
            struct feature_slot *slot=features+feature_count;
            if (!feature_name(slot->path+7,dirent_buf)) continue;
            for(unsigned i=0;i<6;i++)slot->path[i]=feature_dir[i];
            slot->path[6]='\\';
            const uint32_t *size=(const void *)(dirent_buf+0x210);
            unsigned n=size[0];
            if (size[1] || n<64 || n>FEATURE_BYTES) continue;
            struct sl4_header h;
            if (svc->file_read(svc,slot->path,&h,48)!=48 || !valid_feature(&h,n)) continue;
            unsigned bytes=h.block_size+64;
            if (bytes>FEATURE_TOTAL-total) continue;
            uintptr_t raw=(uintptr_t)((void *(*)(void *,uint32_t,uint32_t,uint32_t,uint32_t))
                0xc001d038u)(heap,bytes,0,0,0);
            if (raw<0x40000000u || raw>0x80000000u-bytes) continue;
            uint8_t *buf=(void *)((raw+63u)&~63u);
            if (svc->file_read(svc,slot->path,buf,n+1)!=(int)n ||
                !verified_feature(buf,n) || ((struct sl4_header*)buf)->block_size!=h.block_size) {
                ((void(*)(void*,uintptr_t))0xc001d2b8u)(heap,raw);
                continue;
            }
            for(unsigned i=n;i<h.block_size;i+=4)*(volatile uint32_t *)(void *)(buf+i)=0;
            total+=bytes;
            slot->raw=(uintptr_t)buf;
            slot->policy=0;
            feature_count++;
        }
    }
    ((void(*)(void*,unsigned))0xc0366b58u)(&holder,2);
    svc->publish(svc);
}

static void start_features(struct sl_svc *svc)
{
    for (unsigned i=0;i<feature_count;i++) {
        struct feature_slot *slot=features+i;
        const struct sl4_header *h=(const void *)(uintptr_t)slot->raw;
        uint32_t id=h->sup_id, base=slot->raw+SL_ALIAS;
        unsigned matches=0;
        for(unsigned j=0;j<feature_count;j++)
            matches+=((const struct sl4_header *)(uintptr_t)features[j].raw)->sup_id==id;
        if (matches!=1 || svc->find(svc,id)) continue;
        const char *name=slot->path+7;
        int owner=fpl_v4_register_owner(svc,id,slot->raw,h->block_size,slot->path,name,name);
        if (owner<0 || fpl_v4_invoke_owner(svc,owner,base+h->entry_off)!=SL_KEEP) continue;
        uintptr_t fn=(uintptr_t)svc->find(svc,id);
        if ((fn&1u) && fn>=base+49 && fn<base+h->file_len-12) slot->policy=fn;
    }
}

uint32_t fpl_feature_policy(uint32_t id)
{
    for (unsigned i=0;i<feature_count;i++)
        if (((const struct sl4_header *)(uintptr_t)features[i].raw)->sup_id==id)
            return features[i].policy;
    return 0;
}
#endif
