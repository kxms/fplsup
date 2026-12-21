"""Run the real Thumb entry and mask policy against a mock v4 service table."""
import struct
import sys
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC

data = Path(sys.argv[1]).read_bytes()
for base in (0x10000, 0xc1000000):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    cpu.mem_map(base, 4096)
    cpu.mem_map(0x20000, 0x10000)
    cpu.mem_write(base, data)
    svc, chain, find, provide, done = 0x20000, 0x21000, 0x22000, 0x23000, 0x24000
    cpu.mem_write(svc, struct.pack("<I", 7))
    cpu.mem_write(svc+56, struct.pack("<II", provide+1, find+1))
    cpu.mem_write(chain, struct.pack("<II", 1,12))
    def run(start, end):
        cpu.emu_start(start, end, count=200)
        assert cpu.reg_read(UC_ARM_REG_PC)==end
    def begin():
        cpu.reg_write(UC_ARM_REG_SP, 0x2fff0)
        cpu.reg_write(UC_ARM_REG_LR, done+1)
        cpu.reg_write(UC_ARM_REG_R0, base)
        cpu.reg_write(UC_ARM_REG_R1, svc)
        run(base+49,find)
        assert cpu.reg_read(UC_ARM_REG_R1)==0x434c5046
    def reply(value,end):
        cpu.reg_write(UC_ARM_REG_R0,value)
        run(cpu.reg_read(UC_ARM_REG_LR), end)
    begin()
    reply(0,done)
    assert cpu.reg_read(UC_ARM_REG_R0)==1
    for status in (1,0):
        begin()
        reply(chain,provide)
        assert cpu.reg_read(UC_ARM_REG_R1)==0x50494c46
        fn=cpu.reg_read(UC_ARM_REG_R2)
        assert base+48<=fn<base+len(data) and fn&1
        reply(status,done)
        assert cpu.reg_read(UC_ARM_REG_R0)==status
    for layers in range(64):
        for rotate in (0,1):
            cpu.reg_write(UC_ARM_REG_LR,done+1)
            cpu.reg_write(UC_ARM_REG_R0,layers)
            cpu.reg_write(UC_ARM_REG_R1,rotate)
            run(fn,done)
            expected=sum((3 if rotate else 1) << (4*i) for i in range(6) if layers & (1<<i))
            assert cpu.reg_read(UC_ARM_REG_R0)==expected
print("PASS FSB4 entry, missing service, duplicate service, 256 mask checks")
