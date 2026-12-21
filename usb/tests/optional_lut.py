"""Execute the ordinary v4 service on ARM with mocked SD and shutdown callbacks."""
from pathlib import Path
import struct
import sys
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from display.arm_link import link

services, runtime, firmware = map(Path, sys.argv[1:])
code, meta = link([services/'loader-services.o',runtime])
base = meta['base']
cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
stock = firmware.read_bytes()
for start,size in ((base,65536),(0x10000,65536),(0xc0000000,0x4000000),
                   (0x48000000,0x200000),(0xc8000000,0x200000)):
    cpu.mem_map(start,size)
cpu.mem_write(0xc0000000,stock)
cpu.mem_write(base,code)
regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
def word(n):
    return struct.pack('<I',n)
def read(at):
    return int.from_bytes(cpu.mem_read(at,4),'little')
def call(fn,*args):
    address = base+meta['exports'][fn] if isinstance(fn,str) else fn
    for r,v in zip(regs,args):
        cpu.reg_write(r,v)
    cpu.reg_write(UC_ARM_REG_SP,0x1ff00)
    cpu.reg_write(UC_ARM_REG_LR,0x10000)
    cpu.emu_start(address,0x10000,count=1000000)
    assert cpu.reg_read(UC_ARM_REG_PC)==0x10000
    return cpu.reg_read(UC_ARM_REG_R0)

allocations,opened,shutdown = [],[],[]
def fw(cpu,addr,size,ctx):
    a,b,c,d = [cpu.reg_read(r) for r in regs]
    result = 1
    if addr == 0xc001d038:
        result=0x48000000+sum(allocations)
        allocations.append((b+63)&~63)
    elif addr==0xc03661c8:
        name=bytes(cpu.mem_read(b,64)).split(b'\0')[0]
        opened.append(name)
        result=int(name==b'\\FPLLUT.CFG')
    elif addr==0xc0366278:
        cpu.mem_write(b,flag[:c])
        cpu.mem_write(d,word(min(len(flag),c)))
    elif addr==0xc0024038:
        shutdown.append(b)
    cpu.reg_write(regs[0],result)
    cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
for addr in (0xc001cf78,0xc001d038,0xc001d2b8,0xc000e91c,0xc000eabc,
             0xc03660a8,0xc03661c8,0xc0366278,0xc0366238,0xc03660e8,0xc00239b8,0xc0024038):
    cpu.hook_add(UC_HOOK_CODE,fw,begin=addr,end=addr)

for flag in (b'OFF1',b'OFF1',b'ON01',b'OFF1x'):
    cpu.mem_write(0x11000,bytes(512))
    opened.clear()
    assert call('fpl_v4_boot_region_ready')==0
    result=call('fpl_v4_prepare_boot',0x11000,0x11100)
    assert opened[0]==b'\\FPLLUT.CFG'
    if flag!=b'OFF1':
        # The SD mock contains no LUT pair. Fail instead of silently disabling LUT.
        assert result!=0 and len(opened)>1
        continue
    assert result==0 and len(opened)==1
    svc=read(0x11000)
    assert call('fpl_v4_finish_boot',svc,0x11100)==0 and read(svc)==7
    assert read(0xc072e060)%8==0
    assert call('fpl_v4_boot_region_ready')!=0
    obj=shutdown[-1]
    call(read(obj+4),obj)
    assert call('fpl_v4_boot_region_ready')==0
print('PASS no-LUT boot, shutdown, warm reuse, required LUT pair and malformed flag')
