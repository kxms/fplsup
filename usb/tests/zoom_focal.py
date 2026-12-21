"""Replay lens changes against the GUI focal updater with stock I/O mocked."""
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
src = (root/'display/platform.c').read_text()
body = src[src.index('void fpl_display_platform_zoom_focal'):].split('\n}\n',1)[0]+'\n}\n'
body = body[:body.index('    if(*(const volatile')] + body[body.index('    const volatile uint32_t *lens='):]
body = body.replace('(const volatile uint32_t *)FPL_HYBRID_ZOOM_LENS_STATUS','sample')
body = body.replace('((uint32_t (*)(const void *,uint32_t))0xc06c3960u)(0,optical)','optical')
body = body.replace('((uint32_t (*)(const void *,uint32_t))0xc06c3900u)(0,r->focal_native_value)','1')
fixture = r'''
#include <assert.h>
#include <string.h>
#include "display/runtime.h"
#include "features/policy.h"
#include "features/HybridZoom.c"
struct fpl_display_policies fpl_display_policies={.zoom=fpl_hybrid_zoom_configured_ratio};
static uint32_t sample[3]={400,180,400},shown,type,fpl_plugin_diag[80];
#define focal_report(...) ((void)0)
static uint32_t *field(const char *name){return strstr(name,"Type")?&type:&shown;}
static bool focal_value(const char *name,uint32_t *out){*out=*field(name);return true;}
static bool focal_publish(struct fpl_display_runtime *r,const char *name,uint32_t v,bool restore){
    *field(name)=v;return true;
}
'''
test = r'''
int main(void){
    struct fpl_native_zoom_shared shared={0};
    struct fpl_display_runtime r={.shared_zoom=&shared,.zoom_profile_valid=true};
    shared.settings=FPL_ZOOM_ENABLED|FPL_ZOOM_SHOW_COMBINED;
    for(int i=0;i<=440;i++){
        unsigned f=i<=220?180+i:620-i;
        shown=sample[0]=f;type=1;
        fpl_display_platform_zoom_focal(&r,100,false);
        assert(r.focal_owned && type==0 && shown>=f-5);
        if(f==400)assert(shown==800);
        if(f==290)assert(shown==440);
    }
    sample[0]=400;
    fpl_display_platform_zoom_focal(&r,100,false);
    sample[0]=0;
    for(int i=0;i<3;i++){
        shown=400;
        fpl_display_platform_zoom_focal(&r,100,false);
        assert(shown==800 && r.focal_owned);
    }
    fpl_display_platform_zoom_focal(&r,100,false);
    assert(shown==400 && !r.focal_owned);
    sample[0]=400;
    fpl_display_platform_zoom_focal(&r,100,false);
    assert(shown==800);
    shared.settings=0;
    fpl_display_platform_zoom_focal(&r,100,false);
    assert(shown==400 && type==1 && !r.focal_owned);
    shared.settings=9;
    fpl_display_policies.zoom=0;
    fpl_display_platform_zoom_focal(&r,200,false);
    assert(!r.focal_owned);
}
'''
with tempfile.TemporaryDirectory() as d:
    exe = Path(d)/'test'
    subprocess.run(['clang','-std=c11','-DFPL_DISPLAY_HYBRID_ZOOM_62K',
                    '-DFPL_DISPLAY_HYBRID_ZOOM_SETTINGS','-DFPL_EXTERNAL_FEATURES',
                    '-I',str(root),'-x','c','-','-o',exe],
                   input=fixture+body+test,text=True,check=True)
    subprocess.run([exe],check=True)
print('PASS 441 zoom positions, stock overwrites, dropout, disable, missing BIN')
