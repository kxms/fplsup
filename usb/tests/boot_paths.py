"""Exercise combined startup dispatch, mocking the loader and cache calls."""
import re
import struct
import sys
from hashlib import sha256
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from startup import accelerated_profile as p


def word(value):
    return struct.pack('<I', value)


def check(card):
    core = (card / 'FPLBOTH.BIN').read_bytes()
    count = struct.unpack_from('<I', core, 4)[0]
    pos = 16 + 8 * count
    sections = {}
    for addr, size in struct.iter_unpack('<II', core[16:pos]):
        sections[addr] = core[pos:pos+size]
        pos += size
    script = (card / 'fast-autorun.txt').read_text()
    data = {int(a,16): word(int(b,16)) for a,b in
            re.findall(r'mem set (0x\w+) (0x\w+)', script)}
    loader = b''.join(data[i] for i in range(p.PARKED_LOADER, p.COMBINED_WARM_ENTRY, 4))
    magic = sha256(loader).digest()[:4][::-1]
    for warm, success in ((False,True),(False,False),(True,True),(True,False)):
        cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        for page in (1,0xc072,0xc307,0xc0bd,0xc000,0xc03d):
            cpu.mem_map(page << 16, 65536)
        cpu.reg_write(UC_ARM_REG_SP, 0x1ff00)
        cpu.reg_write(UC_ARM_REG_LR, 0x10000)
        for addr, value in data.items():
            if p.STORE_BOOTSTRAP <= addr < p.STORE_BOOTSTRAP + 256:
                cpu.mem_write(addr, value)
        cpu.mem_write(p.SETTINGS_STORE, magic + loader)
        if warm:
            cpu.mem_write(p.PARKED_LOADER, loader)
            cpu.mem_write(p.COMBINED_WARM_ENTRY, sections[p.COMBINED_WARM_ENTRY])
            cpu.mem_write(p.PARKED_RECORD+16, word(1))
        elif not success:
            cpu.mem_write(p.SETTINGS_STORE+4, word(0))
        calls = []

        def mock(u, addr, size, ctx):
            if addr == p.PARKED_LOADER:
                calls.append(addr)
                assert u.mem_read(addr,len(loader)) == loader
                assert u.mem_read(p.PARKED_SOURCE,4) == word(2 if warm else 3)
                if warm:
                    assert u.mem_read(p.PARKED_RECORD+16,4) == word(2)
                u.mem_write(p.PARKED_RECORD+16,word(success))
            elif addr == p.AUTORUN_ENTRY:
                u.emu_stop()
                return
            u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))

        for addr in (0xc000e91c,0xc000eabc,p.PARKED_LOADER,p.AUTORUN_ENTRY):
            cpu.hook_add(UC_HOOK_CODE,mock,begin=addr,end=addr)
        cpu.emu_start(p.COMBINED_WARM_ENTRY if warm else p.STORE_BOOTSTRAP,0x10000,count=5000)
        assert len(calls) == int(warm or success)
        assert cpu.reg_read(UC_ARM_REG_PC) == (p.AUTORUN_ENTRY if warm and not success else 0x10000)


for path in sys.argv[1:]:
    check(Path(path))
print('PASS fast and instant dispatch', len(sys.argv)-1, 'cards')
