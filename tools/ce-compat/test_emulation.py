from pathlib import Path
import json,struct,pefile
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_ARM,UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_SP,UC_ARM_REG_LR,UC_ARM_REG_PC
from build import ELF,BASE
HERE=Path(__file__).resolve().parent
class Machine:
 def __init__(self,base,load_fail=False,missing=False):
  self.base=base;self.load_fail=load_fail;self.missing=missing;self.calls=[];self.error=0
  self.syms=ELF(HERE/'generated/compat.elf').symbols();p=pefile.PE(str(HERE/'generated/CompatInfo.exe'));p.relocate_image(base)
  self.u=Uc(UC_ARCH_ARM,UC_MODE_ARM);self.u.mem_map(base,(p.OPTIONAL_HEADER.SizeOfImage+4095)&~4095);self.u.mem_write(base,p.get_memory_mapped_image());self.u.mem_map(0x700000,0x20000);self.u.mem_map(0x800000,0x20000)
  names={v:k for k,v in json.loads((HERE/'generated/build-report.json').read_text())['imports'].items()};self.api={}
  for i,x in enumerate(p.DIRECTORY_ENTRY_IMPORT[0].imports):
   a=0x710000+i*4;self.api[a]=names[x.ordinal];self.u.mem_write(x.address,struct.pack('<I',a))
  self.api[0x711000]='Version';self.u.hook_add(UC_HOOK_CODE,self.hook)
 def addr(self,n):return self.syms[n][0]+self.base-BASE
 def string(self,p):
  b=bytearray()
  for i in range(1024):
   c=bytes(self.u.mem_read(p+2*i,2))
   if c==b'\0\0':return b.decode('utf-16le')
   b.extend(c)
  raise AssertionError('unterminated')
 def hook(self,u,a,z,d):
  if a==0x700000:u.emu_stop();return
  if a not in self.api:return
  n=self.api[a];r=[u.reg_read(x) for x in [UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]];ret=1
  assert u.reg_read(UC_ARM_REG_SP)%8==0
  if n=='LoadLibraryW':
   self.calls.append((n,self.string(r[0])));ret=0 if self.load_fail else 44
   if not ret:self.error=126
  elif n=='GetProcAddressW':
   name=self.string(r[1]);self.calls.append((n,name));ret=0x711000 if name=='GetVersionExW' else 0 if self.missing else 0x712000
   if not ret:self.error=127
  elif n=='Version':u.mem_write(r[0]+4,struct.pack('<4I',6,0,12345,3))
  elif n=='GetLastError':ret=self.error
  elif n in ('FreeLibrary','DestroyWindow','PostQuitMessage'):self.calls.append((n,r[0]))
  u.reg_write(UC_ARM_REG_R0,ret);u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
 def call(self,n,*args):
  self.u.reg_write(UC_ARM_REG_SP,0x81f000);self.u.reg_write(UC_ARM_REG_LR,0x700000)
  for i,r in enumerate([UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]):self.u.reg_write(r,args[i] if i<len(args) else 0)
  self.u.emu_start(self.addr(n),0x700004,count=1000000);assert self.u.reg_read(UC_ARM_REG_PC)==0x700000
 def lines(self):
  count=struct.unpack('<I',self.u.mem_read(self.addr('count'),4))[0]
  return [self.string(self.addr('lines')+320*i) for i in range(count)]
passed=0
for base in [BASE,0x210000]:
 for load_fail,missing in [(False,False),(True,False),(False,True)]:
  m=Machine(base,load_fail,missing);m.call('refresh');ls=m.lines();assert len(ls)==26 and ls[0]=='CE 6.0 build 12345'
  assert len([c for c in m.calls if c[0]=='LoadLibraryW'])==4
  assert all(c[1].startswith('\\Windows\\') for c in m.calls if c[0]=='LoadLibraryW')
  assert len([c for c in m.calls if c[0]=='FreeLibrary'])==(0 if load_fail else 4)
  assert any('126' in s for s in ls) if load_fail else any('127' in s for s in ls) if missing else sum('present' in s for s in ls)==20
  # An export address deliberately points to an unmapped executable location;
  # refresh returning proves that availability checks do not invoke exports.
  m.call('proc',9,0x100,8,0);assert ('DestroyWindow',9) in m.calls
  passed+=1
print(f'{passed} ARM cases passed (2 relocation bases, success, LoadLibrary error126, export error127, Back exits)')
