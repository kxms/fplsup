#include "gui_snapshot.h"
static int span(uint32_t a,uint32_t n,uint32_t lo,uint32_t hi){return n&&n<=hi-lo&&a>=lo&&a-lo<=hi-lo-n;}
/* Known native BSS/heap mappings, distinct from owned-image membership.
   Further dereferences require app/layout/reader identity witnesses. */
static int ram(uint32_t a,uint32_t n){return span(a,n,0x43000000u,0x48000000u)||span(a,n,0xc3000000u,0xc8000000u);}
enum { STOCK_SCREENS = 221, MAX_SCREENS = 256, MAX_READER_PAGES = 256 };

static int name_range(uint32_t address, uint32_t bytes)
{
    return span(address, bytes, 0xc18d01b4u, 0xc18d01b4u + 176152u) ||
           ram(address, bytes);
}

static int tools_name(fpl_debug_read8 read, void *ctx, uint32_t address)
{
    static const char name[] = "Y2_5_1";
    if (!name_range(address, sizeof name))
        return 0;
    for (unsigned i = 0; i < sizeof name; ++i)
        if (read(ctx, address + i) != (uint8_t)name[i])
            return 0;
    return 1;
}

void fpl_gui_snapshot(fpl_debug_read32 r,fpl_debug_read8 b,void*c,uint32_t out[32]){
 for(unsigned i=0;i<32;i++)out[i]=0;out[0]=0x31495547u;out[1]=1;out[3]=0xc37b6b10u;
 uint32_t app=r(c,out[3]);out[4]=app;out[20]=r(c,0xc3782aecu);out[17]=r(c,0xc37b6d20u);out[18]=b(c,0xc37b6d44u);
 if(ram(out[20],24)&&!(out[20]&3)&&r(c,out[20]+20)==0xc036f068u)out[21]=r(c,out[20]);
 if(!ram(app,0x900)||(app&3)){out[2]=1;return;}
 out[5]=r(c,app);out[6]=r(c,app+4);out[7]=r(c,app+0x80);out[8]=r(c,app+0x8c);
 if(out[7]<STOCK_SCREENS||out[7]>MAX_SCREENS||
    out[7]>r(c,app+0x84)||!ram(out[8],out[7]*4)||(out[8]&3)){out[2]=2;return;}
 out[9]=r(c,app+0x84c);out[10]=r(c,app+0x848);
 uint32_t layout=out[9]?out[9]:r(c,out[8]);
 if(!ram(layout,100)||(layout&3)||r(c,layout+4)!=app){out[2]=3;return;}
 out[22]=layout;out[23]=r(c,layout+8);uint32_t name=out[23];
 for(unsigned i=0;i<31&&name_range(name,i+1);i++){uint8_t ch=b(c,name+i);out[24+i/4]|=(uint32_t)ch<<((i%4)*8);if(!ch)break;}
 uint32_t reader=r(c,layout+0x24);out[11]=reader;
 if(!ram(reader,0xb8)||(reader&3)){out[2]=4;return;}
 out[12]=r(c,reader+0x24);if(out[12]!=0xc18d01a0u){out[2]=5;return;}
 out[13]=r(c,reader+0x14);out[14]=r(c,reader+0x10);out[15]=r(c,reader+0xac);out[16]=r(c,reader+0xa8);
 /* If the root/vector changed during observation, reject the interpretation. */
 if(r(c,0xc37b6b10u)!=app||r(c,app+0x80)!=out[7]||r(c,app+0x8c)!=out[8])out[2]=6;
}

void fpl_gui_page_report(fpl_debug_read32 r, fpl_debug_read8 b, void *ctx,
                         uint32_t out[FPL_GUI_PAGE_REPORT_WORDS])
{
    fpl_gui_snapshot(r, b, ctx, out);
    for (unsigned i = 32; i < FPL_GUI_PAGE_REPORT_WORDS; ++i)
        out[i] = 0;

    /* Y2_5_1 must be the current page. The reader is shared across layouts. */
    if (out[2] || !out[9] || out[24] != 0x355f3259u || out[25] != 0x315fu)
        return;
    const uint32_t layout = out[9], reader = out[11], index = out[15];
    const uint32_t count = out[16];
    if (!count || count > MAX_READER_PAGES || !ram(index, count * 44u) || (index & 3u))
        return;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t entry = index + i * 44u;
        if (!tools_name(b, ctx, r(ctx, entry + 4u)))
            continue;

        const uint32_t start = r(ctx, entry + 8u);
        const uint32_t cursor = r(ctx, reader + 4u);
        const uint32_t source = r(ctx, reader + 0x0cu);
        const uint32_t tree = r(ctx, layout + 0x0cu);
        const uint32_t allocation = r(ctx, entry + 0x18u);
        if (r(ctx, out[4] + 0x84cu) != layout ||
            r(ctx, layout + 0x24u) != reader ||
            r(ctx, reader + 0xacu) != index ||
            r(ctx, entry + 8u) != start)
            return;
        out[32] = 1;
        out[33] = start == 0x0127b649u ? 1u : 2u;
        if (source == entry + 0x0cu && cursor - start <= 256u * 1024u)
            out[34] = cursor - start;
        out[35] = (tree ? 1u : 0u) | (allocation ? 2u : 0u) |
            (source == entry + 0x0cu ? 4u : 0u);
        return;
    }
}
