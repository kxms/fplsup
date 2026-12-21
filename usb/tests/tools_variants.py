"""Compare the camera compactor with independently built Tools pages."""
import ctypes
import subprocess
import sys
import tempfile
from pathlib import Path

display = Path(__file__).resolve().parents[2] / 'display'
root = Path(sys.argv[1])
# Matrix directory order is desqueeze, tap, flip. Native control order is flip, desqueeze, tap.
def candidate(mask):
    return root / f'menu{((mask & 1) << 2) | (mask >> 1)}'

with tempfile.TemporaryDirectory() as directory:
    lib = Path(directory) / 'tools.so'
    subprocess.run(['clang','-std=c11','-shared','-fPIC','-O2','-I',str(display),
                    '-x','c','-','-o',lib],input='''
#include "menu_variants.h"
bool apply(uint8_t *p, unsigned cap, const uint8_t *d, unsigned n, unsigned mask)
{ return tools_compact(p,cap,d,n,mask); }
''', text=True, check=True)
    apply = ctypes.CDLL(str(lib)).apply
    apply.restype = ctypes.c_bool
    apply.argtypes = [ctypes.c_void_p,ctypes.c_uint,ctypes.c_char_p,ctypes.c_uint,ctypes.c_uint]
    total = 0
    for selected in range(8):
        page = (candidate(selected)/'tools-page.resource').read_bytes()
        edits = (candidate(selected)/'tools-variants.bin').read_bytes()
        for mask in range(8):
            data = ctypes.create_string_buffer(page)
            ok = apply(data,len(page),edits,len(edits),mask)
            assert ok == (mask & ~selected == 0)
            if not ok:
                continue
            expected = (candidate(mask)/'tools-page.resource').read_bytes()
            assert data.raw == expected.ljust(len(page)+1,b'\0'),(selected,mask)
            total += 1
        assert not apply(data,len(page),edits,63,selected)
    print('PASS',total,'Tools subsets, absent combinations and truncated headers')
