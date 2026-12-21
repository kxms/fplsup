"""Exercise the native presenter with real ARM code, no GUI idle callbacks."""
import runpy
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC

root = Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root))
from display.arm_link import link

env = runpy.run_path(str(Path(__file__).with_name('features_v4.py')))
cpu, regs, call = (env[k] for k in ('cpu','regs','call'))
with tempfile.TemporaryDirectory() as tmp:
    obj = Path(tmp)/'event.o'
    subprocess.run(['clang','--target=arm-none-eabi','-mcpu=cortex-a9','-marm','-Os',
                    '-ffreestanding','-I',str(root/'zoom'),'-I',str(root/'usb/resident/fpl-usb-debug'),
                    '-x','c','-','-c','-o',obj],input='''
#include "native_still.h"
static struct fpl_native_zoom_shared native_zoom;
static _Atomic uintptr_t focal_policy;
static unsigned word(unsigned a){return 0;}
static void publish(void){}
#include "focal_presenter.h"
unsigned event(unsigned focal,unsigned settings,unsigned policy,unsigned active){
    native_zoom.armed=active&1;
    native_zoom.presented=(active&2)?100:0;
    native_zoom.settings=settings;
    focal_policy=policy;
    return focal_present((void*)0x1234,focal);
}
''',text=True,check=True)
    code, meta = link([obj])
base = meta['base']
cpu.mem_map(base,65536)
cpu.mem_write(base,code)
cpu.mem_map(0xc3030000,65536)
cpu.mem_map(0xc0590000,65536)
calls = []
def observe(cpu,addr,size,ctx):
    assert cpu.reg_read(regs[0])==0x1234
    arg = cpu.reg_read(regs[1])
    if addr==0xc059ad60:
        calls.append(('stock',arg))
    else:
        key = bytes(cpu.mem_read(arg,20)).split(b'\0')[0].decode()
        calls.append((key,cpu.reg_read(regs[2])))
    cpu.reg_write(regs[0],73)
    cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
for addr in (0xc059ad60,0xc0598e10):
    cpu.hook_add(UC_HOOK_CODE,observe,begin=addr,end=addr)

policy = env['functions']['HybridZoom']
def event(f,settings=9,fn=policy,active=3):
    calls.clear()
    assert call(base+meta['exports']['event'],f,settings,fn,active)==73
    return calls

for wide,tele in ((180,400),(280,2000),(240,900),(200,600)):
    # Telemetry is deliberately ahead of the event.
    cpu.mem_write(0xc30339a4,struct.pack('<III',tele,wide,tele))
    for f in range(wide+1,tele+1):
        result=event(f)
        assert result[0]==('LV_FocalLengthType',0) and result[1][0]=='LV_FocalLength'
        assert abs(result[1][1]-f*(1+(f-wide)/(tele-wide)))<=6+f*.0052
    assert event(tele,11)[1][1]==3*tele
    for args in [(wide,), (tele+1,), (tele,1), (tele,8), (tele,9,0),
                 (tele,9,policy,1), (tele,9,policy,2), (wide+1,13)]:
        assert event(*args)==[('stock',args[0])]
print('PASS native event, four lens ranges, 2x/3x, wide protection and stock paths')
