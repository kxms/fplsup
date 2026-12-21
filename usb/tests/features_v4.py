"""Exercise each actual Thumb image, service registration and math on Unicorn."""
import struct
import sys
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_SP, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC)

root=Path(sys.argv[1])
cpu=Uc(UC_ARCH_ARM,UC_MODE_THUMB)
cpu.mem_map(0xc1000000,65536)
cpu.mem_map(0x20000,65536)
cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xf00000)
cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
svc,chain,find,provide,done,buf,stack=0x20000,0x21000,0x22000,0x23000,0x24000,0x25000,0x2ff00
cpu.mem_write(svc,struct.pack('<I',7))
cpu.mem_write(svc+56,struct.pack('<II',provide+1,find+1))
cpu.mem_write(chain,struct.pack('<II',1,12))
regs=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]
def run(start,end):
    cpu.emu_start(start,end,count=5000)
    assert cpu.reg_read(UC_ARM_REG_PC)==end
def call(addr,*args):
    cpu.reg_write(UC_ARM_REG_SP,stack)
    cpu.reg_write(UC_ARM_REG_LR,done+1)
    for reg,v in zip(regs,args): cpu.reg_write(reg,v)
    if len(args)>4:cpu.mem_write(stack,struct.pack('<'+'I'*(len(args)-4),*args[4:]))
    run(addr,done)
    return cpu.reg_read(regs[0])
def register(base,name,sid):
    data=(root/(name+'.BIN')).read_bytes()
    magic,header,size,block,entry,identity=struct.unpack_from('<4s4I4s',data)
    assert (magic,header,size,identity)==(b'FSB4',48,len(data),sid) and size<=block
    cpu.mem_write(base,data)
    for dependency,duplicate in [(0,0),(chain,1),(chain,0)]:
        cpu.reg_write(UC_ARM_REG_SP,stack)
        cpu.reg_write(UC_ARM_REG_LR,done+1)
        cpu.reg_write(regs[0],base)
        cpu.reg_write(regs[1],svc)
        run(base+entry,find)
        assert cpu.reg_read(regs[1])==0x434c5046
        cpu.reg_write(regs[0],dependency)
        run(cpu.reg_read(UC_ARM_REG_LR),provide if dependency else done)
        if dependency:
            assert cpu.reg_read(regs[1])==int.from_bytes(sid,'little')
            fn=cpu.reg_read(regs[2])
            assert base+48<=fn<base+size and fn&1
            cpu.reg_write(regs[0],duplicate)
            run(cpu.reg_read(UC_ARM_REG_LR),done)
        assert cpu.reg_read(regs[0])==int(not dependency or duplicate)
    return fn
names={'ScreenFlip':b'FLIP','TapZoom':b'TAPZ','Desqueeze':b'DSQZ','HDR':b'HDR4','HybridZoom':b'HYBZ'}
functions={n:register(0xc1000000+4096*i,n,k) for i,(n,k) in enumerate(names.items())}
def words(value):
    return struct.unpack('<II',struct.pack('<d',value))
for ratio in (1,1.333,1.6,2,0.75):
    cpu.mem_write(buf,struct.pack('<4d',0,0,960,640))
    call(functions['Desqueeze'],buf,0,*words(ratio))
    w,h=min(960,960*ratio),min(640,640/ratio)
    assert struct.unpack('<4d',cpu.mem_read(buf,32))==((960-w)/2,(640-h)/2,w,h)
for zoom in (2,4,8):
    for x,y in [(0,0),(480,320),(959,639)]:
        cpu.mem_write(buf,struct.pack('<4d',0,0,960,640))
        call(functions['TapZoom'],buf,0,*words(x),*words(y),zoom)
        w,h=960/zoom,640/zoom
        assert struct.unpack('<4d',cpu.mem_read(buf,32))==(min(max(0,x-w/2),960-w),min(max(0,y-h/2),640-h),w,h)
for i,c in enumerate([(0.8,1,2.6),(1.2,1.5,3.3),(1.5,2,4),(0.8,1,2.6)]):
    call(functions['HDR'],i,buf)
    assert cpu.mem_read(buf,12)==struct.pack('<3f',*c)
for lo,hi in [(18,40),(28,200),(24,90),(20,60)]:
    for flags in range(16):
        for focal in range(lo,hi+1):
            assert call(functions['HybridZoom'],focal,lo,hi,flags,buf)==1
            span=hi-lo
            pos=focal-lo
            if flags&4:pos=max(0,2*pos-span)
            t=(pos*4096+span//2)//span
            if flags&4:t=(t*t*(12288-2*t)+(1<<23))>>24
            expected=4096+(t*(2 if flags&2 else 1) if flags&1 else 0)
            assert struct.unpack('<H',cpu.mem_read(buf,2))[0]==expected
assert call(functions['ScreenFlip'],0x28,1)==0x303000
print('PASS 5 entries, dependency and duplicate failures, tap, desqueeze, HDR, 4864 lens samples, flip')
