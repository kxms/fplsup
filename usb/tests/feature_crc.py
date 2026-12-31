"""The loader's quick file check: right results, run from cached memory.

Usage: feature_crc.py SERVICES
SERVICES is the output directory of lut/build_loader_services.py. The camera
puts the resident at 40000000 or above, not cached, and shows the same memory
80000000 higher, cached. The code is placed there with its addresses moved.
"""
from pathlib import Path
import random,struct,subprocess,sys,tempfile,zlib
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_ARM,UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR,UC_ARM_REG_PC,UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_SP
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from display.arm_link import link

PLACE,CACHED,FILE,STACK,STOP=0x4a000000,0x80000000,0x50000000,0x2ff00,0x30000
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    (d/'host.c').write_text('#include "fpl_v4_adapter.h"\n#include "chain_service.h"\n#include "features_v4.h"\n'
                            'uint32_t test(const uint8_t *p,unsigned n){return feature_crc(p,n);}\n')
    subprocess.run(['clang','--target=arm-none-eabi','-mcpu=cortex-a9','-marm','-Os','-ffreestanding','-ffunction-sections',
                    '-I',sys.argv[1],'-I',str(Path(__file__).resolve().parents[1]/'resident/fpl-usb-debug'),
                    '-c',d/'host.c','-o',d/'host.o'],check=True)
    # Only what the check needs: the rest of the header calls the loader.
    (d/'stubs.c').write_text('int fpl_usb_crc,fpl_v4_firmware_heap,fpl_v4_register_owner,fpl_v4_invoke_owner;\n')
    subprocess.run(['clang','--target=arm-none-eabi','-c',d/'stubs.c','-o',d/'stubs.o'],check=True)
    code,meta=link([d/'host.o',d/'stubs.o'],relocations=True)
code=bytearray(code)
for r in meta['relocations']:
    if not r['movable'] or r['type'] not in (2,43,44): continue
    value=r['value']+PLACE-meta['base']; at=r['offset']; old=struct.unpack_from('<I',code,at)[0]
    if r['type']!=2:
        half=value>>16 if r['type']==44 else value&0xffff
        value=old&~0xf0fff|(half&0xf000)<<4|half&0xfff
    struct.pack_into('<I',code,at,value)

u=Uc(UC_ARCH_ARM,UC_MODE_ARM)
for at in (0x20000,STOP,PLACE,PLACE+CACHED): u.mem_map(at,0x10000)
u.mem_map(FILE,0x20000)
for at in (PLACE,PLACE+CACHED): u.mem_write(at,bytes(code))
steps={PLACE:0,PLACE+CACHED:0}
def count(cpu,at,size,ctx): steps[at&~0xffff]+=1
u.hook_add(UC_HOOK_CODE,count,begin=PLACE,end=PLACE+0xffff)
u.hook_add(UC_HOOK_CODE,count,begin=PLACE+CACHED,end=PLACE+CACHED+0xffff)
def check(data):
    u.mem_write(FILE,data)
    u.reg_write(UC_ARM_REG_R0,FILE); u.reg_write(UC_ARM_REG_R1,len(data))
    u.reg_write(UC_ARM_REG_SP,STACK); u.reg_write(UC_ARM_REG_LR,STOP)
    u.emu_start(PLACE+meta['exports']['test'],STOP)
    assert u.reg_read(UC_ARM_REG_PC)==STOP
    return u.reg_read(UC_ARM_REG_R0)

rng=random.Random(1)
for n in (0,4,8,60,1024,65536):
    data=rng.randbytes(n); assert check(data)==zlib.crc32(data),n
data=bytearray(rng.randbytes(4096)); good=zlib.crc32(data)
for bit in [rng.randrange(8*4096) for _ in range(40)]+[0,8*4096-1]:
    data[bit>>3]^=1<<(bit&7); assert check(bytes(data)) not in (good,)
    data[bit>>3]^=1<<(bit&7)
steps.update({PLACE:0,PLACE+CACHED:0}); check(bytes(65536))
assert steps[PLACE]<1000 and steps[PLACE+CACHED]/65536<8,steps
print(f"PASS file check: {steps[PLACE+CACHED]:,} instructions cached and {steps[PLACE]} uncached for 64 KiB")
