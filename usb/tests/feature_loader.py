"""Execute the resident SD admission code with emulated card, heap and v4 registry."""
import sys,struct,subprocess,tempfile
from pathlib import Path
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_ARM,UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_SP,UC_ARM_REG_LR,UC_ARM_REG_PC
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from display.arm_link import link
from display.build_screenflip import FEATURES
import zlib

root=Path(sys.argv[1])
files={n:(root/(n+'.BIN')).read_bytes() for n in FEATURES}
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)

    (d/'host.c').write_text('''
#include "fpl_v4_adapter.h"
#include "chain_service.h"
#include "features_v4.h"
uint32_t fpl_usb_crc(const uint8_t *p,unsigned n){
 uint32_t x=~0u;
 while(n--){x^=*p++;for(unsigned j=0;j<8;j++)x=(x>>1)^(0xedb88320u&-(x&1u));}
 return ~x;
}
#ifdef REAL_REGISTRY
int test(void) {
 struct sl_svc *s=fpl_v4_service_init((void*)0x50000000,0x8000,(void*)1);
 if (!s || fpl_v4_bind_journal(s,(void*)0x50008000,0x8000)) return -1;
 s->version=SL4_SVC_VERSION;
 s->file_read=(void*)0x30000;
 static uint32_t chain[]={1,12,0};
 if (s->provide(s,FPL_CHAIN_ID,chain)) return -2;
 // Model the three existing home, COL-Share and LUT owners.
 for (unsigned i=0;i<3;i++) {
  if (fpl_v4_register_owner(s,i+1,0x49000000+256*i,256,"base","base","base")!=(int)i) return -3;
  if (s->provide(s,i+1,chain)) return -4;
 }
 stage_features(s);
 start_features(s);
 if (fpl_v4_enter_owner(s,0)) return -5;
 for (unsigned i=0;i<100;i++) s->log(s,"capacity test");
 fpl_v4_leave_owner(s);
 for (unsigned i=0;i<feature_count;i++) {
  struct sl_supinfo info;
  if (s->sups_list(s,i+3,&info) || info.status!=SL_S_LOADED) return -6;
  uint32_t fn=fpl_feature_policy(info.id);
  if (!fn || (uintptr_t)s->find(s,info.id)!=fn) return -7;
  if (((unsigned(*)(unsigned,unsigned))(uintptr_t)fn)(1,1)!=3) return -8;
 }
 return feature_count;
}
#else
static struct sl_svc svc;
void *fpl_v4_firmware_heap(void){return (void*)1;}
int fpl_v4_register_owner(struct sl_svc*s,uint32_t id,uint32_t raw,uint32_t bytes,const char*p,const char*n,const char*d){return 1;}
static uint32_t saved[FEATURE_LIMIT], ids[FEATURE_LIMIT], count;
int fpl_v4_invoke_owner(struct sl_svc*s,uint32_t i,uint32_t entry){
 struct sl4_header *h=(void*)(uintptr_t)(entry-49-SL_ALIAS);
 ids[count]=h->sup_id;saved[count++]=entry;return SL_KEEP;
}
static void *lookup(const struct sl_svc*s,uint32_t id){
 for(unsigned i=0;i<count;i++)if(ids[i]==id)return (void*)(uintptr_t)saved[i];
 return 0;
}
static void publish(const struct sl_svc*s){}
int test(void){
 svc.file_read=(void*)0x30000;svc.find=lookup;svc.publish=publish;
 stage_features(&svc);start_features(&svc);return count;
}
#endif
''')
    subprocess.run(['clang','--target=arm-none-eabi','-mcpu=cortex-a9','-marm','-Os','-ffreestanding','-I',tmp,'-I',sys.argv[2],'-I',str(Path(__file__).resolve().parents[1]/'resident/fpl-usb-debug'),'-c',d/'host.c','-o',d/'host.o'],check=True)
    data,meta=link([d/'host.o'])
    real = len(sys.argv) == 4
    if real:
        subprocess.run(['clang','--target=arm-none-eabi','-mcpu=cortex-a9','-marm','-Os',
                        '-ffreestanding','-DREAL_REGISTRY','-I',sys.argv[2],
                        '-I',str(Path(__file__).resolve().parents[1]/'resident/fpl-usb-debug'),
                        '-c',d/'host.c','-o',d/'real.o'],check=True)
        real_code,real_meta=link([d/'real.o',Path(sys.argv[2])/'loader-services.o',Path(sys.argv[3])])
cases=[]
for mask in range(32):
    card={}
    for i,(name,blob) in enumerate(files.items()):
        if mask & (1<<i):card[name]=blob
        elif mask%4:card[name]=[None,blob[:-1],blob+b'x',blob[:76]+bytes([blob[76]^1])+blob[77:]][mask%4]
    cases.append((card,mask.bit_count()))
flip=files['ScreenFlip']
cases.extend([({'a':flip,'b':flip},0),({'renamed':flip},1),({'old':flip[:-12]},0)])
def revised(offset, value):
    data=bytearray(flip[:-4])
    struct.pack_into('<I',data,offset,value)
    return bytes(data)+struct.pack('<I',zlib.crc32(data))

cases.extend([({'NewPlugin':revised(20,0x54534554)},1),
              ({'ScreenFlip':revised(24,42)},1),
              ({'future':revised(28,0xffffffff)},0),
              ({'badEntry':revised(16,len(flip)+1)},0),
              ({'badCRC':flip[:-4]+bytes(4)},0),
              ({'foreign':b'VBIN'+bytes(252)},0)])
def policies(n):
    result={}
    for i in range(n):
        # Make distinct policy modules, including their provided service IDs.
        blob=flip[:-4].replace(b"FLIP",struct.pack("<I",0x41410000+i))
        result[f"policy{i}"]=blob+struct.pack("<I",zlib.crc32(blob))
    return result

boundaries=[(policies(n),min(n,32)) for n in (31,32,33)]
cases.extend(boundaries)
for index,(card,expected) in enumerate(cases+(boundaries if real else [])):
    registry=index>=len(cases)
    if registry: data,meta=real_code,real_meta
    u=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    for at in (0x30000,0xc0010000,0xc0360000,0x40000000,meta['base']): u.mem_map(at,65536)
    if registry:
        for base in (0xc0000000,0xc0720000,0xc8000000,0x48000000,0x50000000):u.mem_map(base,65536)
        u.mem_write(0xc072e060,struct.pack('<I',0xc072e068))
    u.mem_write(meta['base'],data)
    u.reg_write(UC_ARM_REG_SP,0x3fff0)
    u.reg_write(UC_ARM_REG_LR,0x31000)
    allocations=[]
    names=iter(card)
    def stub(cpu,addr,size,ctx):
        result=1
        arg=cpu.reg_read(UC_ARM_REG_R1)
        if addr==0x30000:
            path=bytes(cpu.mem_read(arg,40)).split(b'\0')[0].decode()
            assert path.startswith('\\fpSup\\')
            blob=card[path[7:-4]][:cpu.reg_read(UC_ARM_REG_R3)]
            cpu.mem_write(cpu.reg_read(UC_ARM_REG_R2),blob)
            result=len(blob)
        elif addr==0xc000e91c:
            for at in allocations:
                cpu.mem_write(at+0x80000000,bytes(cpu.mem_read(at,256)))
        elif addr==0xc0366ba8:
            assert bytes(cpu.mem_read(arg,7))==b'\\fpSup\0'
        elif addr==0xc0366c10:
            name=next(names,None)
            if name:
                cpu.mem_write(arg,(name+'.BIN').encode('utf-16le'))
                cpu.mem_write(arg+0x210,struct.pack('<I',len(card[name])))
            else: result=0
        elif addr==0xc001d038:
            result=(0x48000000 if registry else 0x40000000)+2048*len(allocations)
            allocations.append(result)
        cpu.reg_write(UC_ARM_REG_R0,result)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    for a in (0x30000,0xc001d038,0xc001d2b8,0xc0366b30,0xc0366ba8,0xc0366c10,0xc0366b58):
        u.hook_add(UC_HOOK_CODE,stub,begin=a,end=a)
    if registry:
        for a in (0xc001cf78,0xc000e91c,0xc000eabc):u.hook_add(UC_HOOK_CODE,stub,begin=a,end=a)
    u.emu_start(meta['base']+meta['exports']['test'],0x31000,count=2000000)
    assert u.reg_read(UC_ARM_REG_PC)==0x31000
    assert u.reg_read(UC_ARM_REG_R0)==expected,(list(card),expected,u.reg_read(UC_ARM_REG_R0))
print('PASS',len(cases),'discovery cases')
if real: print("PASS 31/32/33 SD policies with the compiled v4 owner and service tables")
