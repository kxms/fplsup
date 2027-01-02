"""Run the resident's boot preparation and check that it wakes the screen task.

Usage: boot_wake.py BUILD MAIN.bin
BUILD holds resident.bin and symbols.json of build_resident.py. The redraw calls are the
firmware's own; the card, the loader's file stages and the event flags are not.
"""
import json,struct,sys
from pathlib import Path
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_ARM,UC_HOOK_CODE
from unicorn.arm_const import *

build,firmware=Path(sys.argv[1]),Path(sys.argv[2]).read_bytes()
meta=json.loads((build/'symbols.json').read_text())
image=(build/'resident.bin').read_bytes()
BASE,names=meta['base'],meta['exports']
SERVICE,STOP,GUARD,SCREEN=0x20000,0x10000,0xc3782bbc,0xc3782ac8
DRAW,LAYERS=0x21000,0x22000
REGS=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]
PENDING=2

def boot(screen_exists,manager=0,install=1):
    u=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    u.mem_map(0xc0000000,0x4000000)
    u.mem_write(0xc0000000,firmware)
    u.mem_map(BASE&~0xffff,(len(image)+0x2ffff)&~0xffff)
    u.mem_write(BASE,image)
    u.mem_map(STOP,0x20000)
    word=lambda at: struct.unpack('<I',u.mem_read(at,4))[0]
    put=lambda at,*v: u.mem_write(at,struct.pack(f'<{len(v)}I',*v))
    # Service table: provide, find and file_read are the entries used here.
    for i in range(2,40): put(SERVICE+4*i,0x23000+4*i)
    put(SCREEN,DRAW,LAYERS)
    put(DRAW+20,0x111)                          # event objects of both parts
    put(LAYERS+52,0x222)
    for at in range(GUARD-32,GUARD+1,8): put(at,int(screen_exists))
    flags,events,shared={0x111:0,0x222:0},[],[0]
    phase=lambda: call('fpl_lut_boot_report',0x24000) and None or word(0x24004)
    def stub(result=0):
        def run(cpu,at,size,ctx):
            cpu.reg_write(REGS[0],result(*[cpu.reg_read(r) for r in REGS]) if callable(result) else result)
            cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
        return run
    def prepared(service,*_): put(service,SERVICE); return 0
    def provide(svc,sid,at,*_): shared[0]=at; return 0
    def set_flags(handle,bits,*_):
        flags[handle]|=bits; events.append((handle,bits)); return 0
    def clear_flags(handle,keep,*_): flags[handle]&=keep; return 0
    def read_flags(handle,out,*_): put(out,0,0,flags[handle]); return 0
    def constructed(*_): raise AssertionError('the loader constructed the screen object')
    stubs={BASE+names[n]:r for n,r in {
        'fpl_v4_boot_region_ready':0,'fpl_v4_prepare_boot':prepared,'fpl_v4_prepare_home_boot':prepared,
        'fpl_v4_firmware_heap':0,'fpl_v4_preflight_manager':manager,'fpl_v4_discard_boot':0,
        'aux_resident_install':install}.items()}
    stubs.update({0x23000+4*i:0xffffffff for i in range(2,40)})
    stubs.update({0x23000+56:provide,0x23000+60:lambda *_:shared[0],
                  0xc0016b9c:set_flags,0xc00169c8:clear_flags,0xc01f5460:read_flags,0xc00131e4:constructed})
    # The card: every file operation fails.
    stubs.update({at:0 for at in (0xc04408b8,0xc03660a8,0xc03661c8,0xc0366278,0xc0366238,0xc03660e8)})
    for at,result in stubs.items(): u.hook_add(UC_HOOK_CODE,stub(result),begin=at,end=at)
    def call(name,*args):
        for r,v in zip(REGS,args): u.reg_write(r,v)
        u.reg_write(UC_ARM_REG_SP,0x2ff00)
        u.reg_write(UC_ARM_REG_LR,STOP)
        u.emu_start(BASE+names[name],STOP,count=2000000)
        assert u.reg_read(UC_ARM_REG_PC)==STOP,(name,hex(u.reg_read(UC_ARM_REG_PC)))
        return u.reg_read(REGS[0])
    assert call('fpl_lut_boot_request')==1
    states=[]
    u.hook_add(UC_HOOK_CODE,lambda *_: states.append(1),begin=0xc05244f8,end=0xc05244f8)
    call('fpl_lut_boot_prepare',0x25000,0)
    return phase(),events,len(states)

# The screen task waits for any of these events, forever.
wait=struct.unpack_from('<9I',firmware,0x5255f0)
assert wait[2]==0xe3e01000 and wait[5]==0xe3001207          # timeout -1, flags 0x207
phase,events,redraws=boot(True)
assert phase==PENDING and redraws==1,(phase,events)
assert events==[(0x222,4),(0x111,4)] and events[-1][1]&0x207,events
phase,events,redraws=boot(False)
assert phase==PENDING and not events and not redraws
for failure in ({'manager':0xffffffff},{'install':0}):
    phase,events,redraws=boot(True,**failure)
    assert phase!=PENDING and not events and not redraws,(failure,phase)
print('PASS screen task woken once, not before it exists, not after a rejected start')
