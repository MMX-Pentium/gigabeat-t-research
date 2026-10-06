"""限定エミュレーション。実機/完全なEBootを再現しない。改変BINは生成しない。"""
import pathlib,struct,json,pefile
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_ARM,UC_HOOK_CODE
from unicorn.arm_const import *
p=pefile.PE('gbt_update_1_2_us/FW/pmcboot_dump/nk.exe')
u=Uc(UC_ARCH_ARM,UC_MODE_ARM)
for a,n in [(0x88040000,0x60000),(0xa8040000,0x60000),(0x88100000,0x200000),(0x10000000,0x10000)]:u.mem_map(a,n)
for s in p.sections:u.mem_write(p.OPTIONAL_HEADER.ImageBase+s.VirtualAddress,s.get_data())
stop=0x10000000; stack=0x10008000; results=[]
# OEMVerifyMemoryの実命令を実行。通常OS外も含め常にTRUE。
for addr,size in [(0x88128000,0xda7d04),(0x88069ca0,8),(0,0xffffffff)]:
 u.reg_write(UC_ARM_REG_R0,addr);u.reg_write(UC_ARM_REG_R1,size);u.reg_write(UC_ARM_REG_LR,stop)
 u.emu_start(0x88061164,stop,count=20)
 results.append({'test':'OEMVerifyMemory','addr':hex(addr),'size':hex(size),'result':u.reg_read(UC_ARM_REG_R0)})
# ローダーの実レコード読込ブロック、実OEMMapMemAddrを実行。
# 6110cのflash判定だけはboot RAMアドレスについて0とする。
# OEMReadDataを入力供給スタブにする。実USB、FAT、MMUは再現しない。
payload=struct.pack('<II',0xe3a00001,0xe12fff1e)
header=0x10001000
u.mem_write(header,struct.pack('<II',0x88128000,0xda7d04))
u.mem_write(0x88097060,struct.pack('<I',0))
u.mem_write(stack+0x10,struct.pack('<I',0x88069ca0))
u.mem_write(stack+0xc,struct.pack('<I',len(payload)))
u.mem_write(stack+4,struct.pack('<I',sum(payload)))
u.reg_write(UC_ARM_REG_SP,stack);u.reg_write(UC_ARM_REG_R5,header);u.reg_write(UC_ARM_REG_R1,0x88069ca0)
reads=[]
def hook(uc,address,size,data):
 if address==0x8806110c:
  uc.reg_write(UC_ARM_REG_R0,0);uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
 if address==0x8805fed4:
  n=uc.reg_read(UC_ARM_REG_R0);dest=uc.reg_read(UC_ARM_REG_R1)
  assert n==len(payload)
  reads.append({'destination':hex(dest),'length':n});uc.mem_write(dest,payload)
  uc.reg_write(UC_ARM_REG_R0,1);uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
h=u.hook_add(UC_HOOK_CODE,hook)
u.emu_start(0x8806952c,0x88069580,count=1000)
results.append({'test':'actual_record_load_block','stubs':['OEMReadData input delivery','flash-classifier return 0 for boot RAM'],'reads':reads,'sum':u.reg_read(UC_ARM_REG_R2),'checksum':sum(payload),'written':bytes(u.mem_read(0xa8069ca0,8)).hex()})
u.hook_del(h)
u.reg_write(UC_ARM_REG_LR,stop);u.reg_write(UC_ARM_REG_R0,0)
u.emu_start(0xa8069ca0,stop,count=20)
results.append({'test':'RAM_only_modified_signature_function_entry','result':u.reg_read(UC_ARM_REG_R0),'limitation':'Unicorn executes uncached alias directly; real MMU/cache coherency and full boot unverified'})
pathlib.Path('analysis/emulation_results.json').write_text(json.dumps(results,indent=2))
print(json.dumps(results,indent=2))
