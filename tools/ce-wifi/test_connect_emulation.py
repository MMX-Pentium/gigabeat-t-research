"""WiFiConnect ARM PE integration checks with simulated ROM APIs; no device access."""
from pathlib import Path
import hashlib,json,struct
import pefile
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_ARM,UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0,UC_ARM_REG_SP,UC_ARM_REG_PC,UC_ARM_REG_LR
from build import ELF,BASE
from test_emulation import Machine as Common,REGS,STOP,STUB,STACK
HERE=Path(__file__).resolve().parent
DYNAMIC={
'?WLAN_GetPowerStatus@@YAHPAH@Z':'power','?WLAN_GetConnectStatus@@YAHPAHPAG@Z':'link',
'?WLAN_GetLastError@@YAIXZ':'error','?WLAN_PowerOn@@YAHXZ':'on','?WLAN_Disconnect@@YAHXZ':'disconnect',
'?WLAN_ConnectCancel@@YAHXZ':'cancel',
'?WLAN_Connect@@YAHPBGW4_NDIS_802_11_NETWORK_INFRASTRUCTURE@@W4_NDIS_802_11_AUTHENTICATION_MODE@@W4_NDIS_802_11_WEP_STATUS@@K0KK00@Z':'connect',
'?WLAN_SetIPConfig@@YAHHPBG0000@Z':'setIP','?WLAN_GetIPStatus@@YAHPAG0000@Z':'getIP',
'?GetInstance@CWiFiSettingDB@@SA?AW4SD_RESULT@@PAPAV1@@Z':'dbGet',
'?GetNetCfgList@CWiFiSettingDB@@QBAABUtagNetCfgList@@XZ':'dbList',
'?Shutdown@CWiFiSettingDB@@SA?AW4SD_RESULT@@XZ':'dbShutdown'}
CONNECT_NAME=next(name for name,role in DYNAMIC.items() if role=='connect')
PROLOGUE=bytes.fromhex('f0402de9dcd04de20370a0e10260a0e10150a0e10040a0e10030a0e34020a0e3')
VARS=('getPower','getLink','apiError','powerOn','disconnectAP','cancelConnect','connectAP','setIP','getIP','dbGet','dbList','dbShutdown')
class Machine(Common):
 def __init__(self,base):
  self.base=base;self.syms=ELF(HERE/'generated/connect.elf').symbols()
  pe=pefile.PE(str(HERE/'generated/WiFiConnect.exe'));pe.relocate_image(base)
  self.uc=Uc(UC_ARCH_ARM,UC_MODE_ARM);self.uc.mem_map(base,(pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095);self.uc.mem_write(base,pe.get_memory_mapped_image())
  self.uc.mem_map(STOP,0x20000);self.uc.mem_map(STACK,0x20000)
  names={v:k for k,v in json.loads((HERE/'generated/connect-build-report.json').read_text())['imports'].items()};self.apis={}
  for i,imp in enumerate(pe.DIRECTORY_ENTRY_IMPORT[0].imports):
   a=STUB+i*4;self.apis[a]=names[imp.ordinal];self.uc.mem_write(imp.address,struct.pack('<I',a))
  self.dynamic={}
  for i,(ex,role) in enumerate(DYNAMIC.items()):
   a=STUB+0x1000+i*4;self.dynamic[ex]=a;self.apis[a]=role
  self.connect_pointer=STUB+0x4000;self.uc.mem_write(self.connect_pointer,PROLOGUE);self.apis[self.connect_pointer]='connect';self.dynamic[CONNECT_NAME]=self.connect_pointer
  self.power_pointer=self.connect_pointer+0x900;self.dynamic['?WLAN_PowerOn@@YAHXZ']=self.power_pointer;self.apis[self.power_pointer]='on'
  self.ordinal={7:self.connect_pointer,36:self.power_pointer,8:self.dynamic['?WLAN_ConnectCancel@@YAHXZ']};self.max_export_name=None;self.lookup_error=127
  self.calls=[];self.power=0;self.connected=False;self.ip='0.0.0.0';self.ssid='Saved AP';self.stop_set=False;self.waits=[0];self.error=42;self.fail=set();self.duplicate=False;self.missing=set();self.worker_done=False;self.file_attributes=0;self.file_exists=True;self.connect_sets_stop=False;self.cancel_clears_busy=True;self.link_sequence=[]
  self.thread_fail_call=0;self.thread_calls=0;self.missing_dll=set()
  self.profile=self.make_profile();self.dbptr=STACK+0x1000;self.listptr=STACK+0x2000
  self.uc.mem_write(self.listptr,struct.pack('<I',1)+self.profile)
  self.uc.hook_add(UC_HOOK_CODE,self.hook)
 def w(self,p,s):self.uc.mem_write(p,s.encode('utf-16le')+b'\0\0')
 def make_profile(self):
  p=bytearray(0x8e0)
  def d(off,v):struct.pack_into('<I',p,off,v)
  def s(off,v):b=v.encode('utf-16le')+b'\0\0';p[off:off+len(b)]=b
  d(0,0);s(0x10,'Saved AP');d(0x54,7);d(0x58,6);d(0x5c,10);s(0x60,'secret-key');d(0xe4,2);d(0xe8,1);s(0xec,'10.0.0.4');s(0x10c,'255.255.255.0');s(0x12c,'10.0.0.1');d(0x14c,1);s(0x150,'10.0.0.1')
  return bytes(p)
 def init(self):
  for v,e in zip(VARS,DYNAMIC):self.writeint(v,self.dynamic[e])
  self.uc.mem_write(self.address('profiles'),self.profile);self.writeint('profileCount',1);self.writeint('window',9);self.writeint('stopEvent',22);self.writeint('workerThread',33)
 def hook(self,uc,a,size,data):
  if a==STOP:uc.emu_stop();return
  if a not in self.apis:return
  n=self.apis[a];args=tuple(self.arg(i) for i in range(4));ret=1
  assert uc.reg_read(UC_ARM_REG_SP)%8==0,'Misaligned ABI '+n
  if n=='power':self.calls.append((n,));uc.mem_write(args[0],struct.pack('<I',self.power));ret=n not in self.fail
  elif n=='link':
   if self.link_sequence:self.connected,self.ip=self.link_sequence.pop(0)
   self.calls.append((n,));uc.mem_write(args[0],struct.pack('<I',int(self.connected)));self.w(args[1],self.ssid if self.connected else '');ret=n not in self.fail
  elif n=='getIP':
   self.calls.append((n,));self.w(args[0],self.ip)
   for i in range(1,5):self.w(self.arg(i),'')
   ret=n not in self.fail
  elif n=='error':ret=self.error
  elif n in ('on','disconnect','cancel'):
   self.calls.append((n,));ret=n not in self.fail
   if n=='on' and ret:self.power=1
   if n=='disconnect' and ret:self.connected=False;self.ip='0.0.0.0'
   if n=='cancel' and self.cancel_clears_busy:self.writeint('busy',0)
  elif n=='setIP':
   ar=tuple(self.arg(i) for i in range(6));self.calls.append((n,ar[0],*[self.string(x) for x in ar[1:]]));ret=n not in self.fail
  elif n=='connect':
   ar=tuple(self.arg(i) for i in range(10));assert self.string(ar[0])=='Saved AP' and ar[1:5]==(1,7,6,2) and self.string(ar[5])=='secret-key' and ar[6:]==(10,0,0,0),'Ten argument ABI including explicit no-hotspot-login'
   self.calls.append((n,'credentials-redacted'));ret=n not in self.fail
   if ret:self.connected=True;self.ip='10.0.0.8'
   if self.connect_sets_stop:self.stop_set=True
  elif n=='WaitForSingleObject':
   self.calls.append((n,args[0],args[1]))
   if args[0] in (33,34):self.worker_done=True;ret=0
   elif args[0]==23:ret=0
   elif args[1]==0:ret=0 if self.stop_set else 258
   elif args[1]==250:ret=0 if self.stop_set else 258
   else:ret=self.waits.pop(0) if self.waits else 0
  elif n=='GetFileAttributesW':self.calls.append((n,self.string(args[0])));ret=self.file_attributes if self.file_exists else 0xffffffff
  elif n=='dbGet':self.calls.append((n,));uc.mem_write(args[0],struct.pack('<I',self.dbptr));ret=1
  elif n=='dbList':self.calls.append((n,args[0]));ret=self.listptr
  elif n=='dbShutdown':self.calls.append((n,))
  elif n=='CreateEventW':
   title=self.string(args[3]);self.calls.append((n,title));ret=11 if title else 22;self.error=183 if title and self.duplicate else 0
  elif n=='CreateThread':
   self.calls.append((n,args[2]));self.thread_calls+=1;ret=0 if self.thread_calls==self.thread_fail_call else 34 if args[2]==self.address('cancelMonitor') else 33
  elif n=='GetLastError':ret=self.error
  elif n=='SetLastError':self.error=args[0]
  elif n=='LoadLibraryW':
   path=self.string(args[0]);self.calls.append((n,path));ret=0 if path in self.missing_dll else 44
   if not ret:self.error=126
  elif n=='GetProcAddressW':
   if args[1]<=0xffff:
    ordinal=args[1];self.calls.append((n,ordinal));ret=self.ordinal.get(ordinal,0)
   else:
    ex=self.string(args[1]);assert ex in DYNAMIC,ex;self.calls.append((n,ex));ret=0 if ex in self.missing or (self.max_export_name is not None and len(ex)>self.max_export_name) else self.dynamic[ex]
    if not ret:self.error=self.lookup_error
  elif n=='FindWindowW':self.calls.append((n,self.string(args[0]),self.string(args[1])));ret=9
  elif n=='GetMessageW':ret=0
  elif n=='GetSystemMetrics':ret=240 if args[0]==0 else 320
  elif n=='CreateWindowExW':ret=9
  elif n=='GetClientRect':uc.mem_write(args[1],struct.pack('<4i',0,0,240,320))
  elif n=='DrawTextW':self.calls.append((n,self.string(args[1])))
  elif n=='EventModify':self.calls.append((n,args[0],args[1]));self.stop_set=args[0]==22 or self.stop_set
  elif n=='ExitThread':self.calls.append((n,args[0]));uc.emu_stop();return
  elif n in ('PostMessageW','ShowWindow','DestroyWindow','CloseHandle','FreeLibrary','SetForegroundWindow','SetFocus','InvalidateRect','DeleteObject'):
   self.calls.append((n,*args))
   if n=='FreeLibrary' and self.integer('workerThread'):assert self.worker_done
  uc.reg_write(UC_ARM_REG_R0,int(ret)&0xffffffff);uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
def tests(base):
 results=[]
 def check(name,fn):m=Machine(base);m.init();fn(m);results.append(name)
 def first(m):
  m.call('monitor',0);assert len(m.has('on'))==1 and len(m.has('connect'))==1 and m.integer('stage')==7
  assert m.has('setIP')==[('setIP',1,'10.0.0.4','255.255.255.0','10.0.0.1',None,None)]
  assert not m.has('SendMessageW');assert m.integer('ipValid')==1
 check('Before stock UI: direct power and exact MET802 native 10/6 argument calls',first)
 def healthy(m):m.power=1;m.connected=True;m.ip='10.0.0.9';m.call('monitor',0);assert not m.has('disconnect') and not m.has('connect') and m.integer('stage')==7
 check('Healthy link and IPv4 leaves current connection untouched',healthy)
 def stale(m):m.power=1;m.connected=True;m.call('monitor',0);assert m.has('disconnect') and m.has('connect')
 check('Link without valid IP releases old lease and reconnects',stale)
 def failed(m):m.fail.add('connect');m.call('monitor',0);assert m.integer('lastError')==42 and ('WaitForSingleObject',22,15000) in m.calls
 check('Authentication failure reports numeric error and delays retry',failed)
 def failedip(m):m.fail.add('setIP');m.call('monitor',0);assert not m.has('connect') and m.integer('lastError')==42
 check('IP configuration failure prevents authentication',failedip)
 def unknownip(m):m.power=1;m.connected=True;m.ip='10.0.0.9';m.fail.add('getIP');m.call('monitor',0);assert not m.has('disconnect') and not m.has('connect') and m.integer('lastError')==42
 check('Unknown IP query error does not destroy existing link',unknownip)
 def noip(m):m.power=1;m.connected=True;m.fail.add('getIP');m.error=22;m.call('monitor',0);assert m.has('disconnect') and m.has('connect')
 check('MET802 no-IP error 22 permits reconnect',noip)
 def preconnect_noip(m):m.power=1;m.connected=False;m.fail.add('getIP');m.error=22;m.call('monitor',0);assert m.has('connect') and m.integer('attempts')==1
 check('Before first association, MET802 error 22 starts authentication instead of waiting forever',preconnect_noip)
 def old_noip(m):m.power=1;m.connected=True;m.fail.add('getIP');m.error=21;m.call('monitor',0);assert not m.has('disconnect') and not m.has('connect') and m.integer('lastError')==21
 check('Old ROM error 21 is not mistaken for MET802 no-IP status',old_noip)
 def otherap(m):m.power=1;m.connected=True;m.ip='10.0.0.9';m.ssid='Other AP';m.call('monitor',0);assert m.has('disconnect') and m.has('connect')
 check('Explicitly selected profile replaces a different connected SSID',otherap)
 def reconnect(m):m.power=1;m.link_sequence=[(True,'10.0.0.9'),(False,'0.0.0.0'),(True,'10.0.0.8')];m.waits=[258,0];m.call('monitor',0);assert len(m.has('connect'))==1 and m.integer('attempts')==1 and m.integer('stage')==7
 check('Background second poll reconnects after a healthy connection drops',reconnect)
 def stopped(m):m.stop_set=True;m.call('monitor',0);assert not m.has('power') and m.integer('finished')==1
 check('Already stopped worker never touches WLAN',stopped)
 def cancel(m):m.stop_set=True;m.writeint('busy',1);m.call('cancelMonitor',0);assert len(m.has('cancel'))==1
 check('Cancellation thread calls native cancel while Connect is busy',cancel)
 def afterstop(m):m.connect_sets_stop=True;m.call('monitor',0);assert len(m.has('link'))==1 and m.integer('busy')==0
 check('Stop during native Connect skips subsequent link/IP calls',afterstop)
 def hide(m):m.call('procedure',9,0x100,8,0);assert m.has('ShowWindow')[0][1:3]==(9,0) and not m.has('EventModify') and not m.has('DestroyWindow')
 check('Back hides UI without stopping background reconnect',hide)
 def stop(m):m.call('procedure',9,0x100,0xb3,0);assert m.has('EventModify') and not m.has('DestroyWindow');m.call('procedure',9,0x8001,0,0);assert m.has('DestroyWindow')
 check('Play requests cancellation and destroys UI only after worker finish',stop)
 def profiles(m):m.call('loadProfiles');assert m.integer('profileCount')==1 and m.has('dbShutdown') and not m.has('CreateThread')
 check('Existing database profiles load without flush or auto-connect',profiles)
 def absent(m):m.file_exists=False;m.call('loadProfiles');assert not m.has('dbGet') and m.integer('profileCount')==0 and m.integer('lastError')==2
 check('Missing EDB prevents native database creation',absent)
 def directory(m):m.file_attributes=0x10;m.call('loadProfiles');assert not m.has('dbGet') and m.integer('profileCount')==0
 check('Directory at EDB path prevents database initialization',directory)
 def staticip(m):
  m.uc.mem_write(m.address('profiles')+0xe8,struct.pack('<I',0));m.uc.mem_write(m.address('profiles')+0x14c,struct.pack('<I',0));m.call('monitor',0)
  assert m.has('setIP')==[('setIP',0,'10.0.0.4','255.255.255.0','10.0.0.1','10.0.0.1',None)]
 check('Static IPv4 and manual DNS use saved fields at native ABI offsets',staticip)
 def bad(m):m.uc.mem_write(m.listptr,struct.pack('<I',6));m.call('loadProfiles');assert m.integer('profileCount')==0 and m.integer('lastError')==0x10011
 check('Unsupported profile count rejected and DB closed',bad)
 def badkey(m):m.uc.mem_write(m.listptr+4+0x5c,struct.pack('<I',65));m.call('loadProfiles');assert m.integer('profileCount')==0 and m.integer('lastError')==0x10012
 check('Invalid key length is rejected before connecting',badkey)
 def truncated(m):m.uc.mem_write(m.listptr+4+0x5c,struct.pack('<I',11));m.call('loadProfiles');assert m.integer('profileCount')==0 and m.integer('lastError')==0x10012
 check('Declared key length exceeding terminated string is rejected',truncated)
 def duplicate(m):m.duplicate=True;m.call('entry');assert not m.has('LoadLibraryW') and not m.has('CreateThread') and m.has('PostMessageW')[0][2]==0x8002
 check('Duplicate launch reveals resident instance without new threads',duplicate)
 def entry(m):m.writeint('workerThread',0);m.call('entry');assert len(m.has('GetProcAddressW'))==12 and not m.has('CreateThread');assert bytes(m.uc.mem_read(m.address('profiles'),0x8e0*5))==bytes(0x8e0*5)
 check('Entry resolves native exports but requires explicit OK; clears secrets on exit',entry)
 def missingapi(m):m.writeint('workerThread',0);m.missing.add(next(iter(DYNAMIC)));m.call('entry');assert m.integer('apiReady')==0 and not m.has('dbGet');m.call('procedure',9,0x100,13,0);assert not m.has('CreateThread') and not m.has('dbGet')
 check('Missing WLAN export blocks initial load and later OK retry safely',missingapi)
 def dependency_name(m):
  m.writeint('workerThread',0);m.missing.add(next(iter(DYNAMIC)));m.call('entry');assert m.string(m.integer('failedAPI'))=='WLAN_GetPowerStatus' and m.integer('lastError')==127
  m.call('procedure',9,15,0,0);assert ('DrawTextW','Resolve: WLAN_GetPowerStatus') in m.calls
 check('Missing export names the first failing API on screen',dependency_name)
 def dllfailure(m):
  m.writeint('workerThread',0);m.missing_dll.add('\\Windows\\WLANLib.dll');m.call('entry');assert m.string(m.integer('failedAPI'))=='\\Windows\\WLANLib.dll' and m.integer('lastError')==126 and not m.has('dbGet')
 check('Missing DLL names its path and blocks profile access',dllfailure)
 def cancel_creation_failure(m):
  m.writeint('workerThread',0);m.writeint('apiReady',1);m.thread_fail_call=1;m.call('procedure',9,0x100,13,0)
  assert m.has('CreateThread')==[('CreateThread',m.address('cancelMonitor'))] and not m.integer('workerThread') and not m.integer('stopEvent') and not m.has('connect')
 check('Cancellation thread creation failure prevents connection worker start',cancel_creation_failure)
 def worker_creation_failure(m):
  m.writeint('workerThread',0);m.writeint('apiReady',1);m.thread_fail_call=2;m.call('procedure',9,0x100,13,0)
  assert m.has('CreateThread')==[('CreateThread',m.address('cancelMonitor')),('CreateThread',m.address('monitor'))]
  assert ('WaitForSingleObject',34,0xffffffff) in m.calls and not m.integer('cancelThread') and not m.integer('stopEvent') and not m.has('connect')
 check('Worker creation failure signals and joins cancellation thread before cleanup',worker_creation_failure)
 def privacy(m):m.call('procedure',9,15,0,0);assert all('secret-key' not in c[1] for c in m.has('DrawTextW'))
 check('Screen never renders saved authentication key',privacy)
 def ipv4(m):
  p=STACK+0x3000
  for s,expected in [('0.0.0.0',0),('10.0.0.8',1),('256.1.1.1',0),('1..1.1',0),('1.2.3',0)]:m.w(p,s);m.call('validIP',p);assert m.uc.reg_read(UC_ARM_REG_R0)==expected
 check('IPv4 state validation rejects empty/zero/malformed addresses',ipv4)
 def stride(m):
  second=bytearray(m.profile);struct.pack_into('<I',second,0,1);m.w(m.listptr,'');m.uc.mem_write(m.listptr,struct.pack('<I',2)+m.profile+bytes(second));m.call('loadProfiles')
  assert m.integer('profileCount')==2 and bytes(m.uc.mem_read(m.address('profiles')+0x8e0,0x8e0))==bytes(second)
 check('Two profiles use verified MET802 0x8e0 byte stride',stride)
 def enterprise(m):
  m.writeint('workerThread',0);m.writeint('apiReady',1);m.uc.mem_write(m.address('profiles')+0x54,struct.pack('<I',3));m.call('procedure',9,0x100,13,0);assert m.integer('lastError')==0x10013 and not m.has('CreateThread') and not m.has('connect')
 check('Unsupported enterprise authentication rejected before connection worker',enterprise)
 def longname(m):
  m.writeint('workerThread',0);m.max_export_name=128;m.call('entry');assert m.integer('apiReady')==1 and m.has('dbGet') and m.integer('connectAP')==m.connect_pointer
  assert [c[1] for c in m.has('GetProcAddressW') if isinstance(c[1],int)]==[36,8,7]
 check('Simulated 128-character name limit permits verified MET802 ordinal only',longname)
 def nofallback(m):
  m.writeint('workerThread',0);m.call('entry');assert not [c for c in m.has('GetProcAddressW') if isinstance(c[1],int)]
 check('Successful named lookup never queries ordinals',nofallback)
 def ordinal_call(m):
  m.writeint('library',44);m.max_export_name=128;m.call('resolveConnect',44);assert m.uc.reg_read(UC_ARM_REG_R0)==m.connect_pointer
  m.writeint('connectAP',m.connect_pointer);m.call('monitor',0);assert len(m.has('connect'))==1 and m.integer('stage')==7
 check('Verified ordinal candidate receives the exact ten-argument ABI',ordinal_call)
 def wronganchor(m):
  m.writeint('workerThread',0);m.max_export_name=128;m.ordinal[36]+=4;m.call('entry');assert not m.integer('apiReady') and not m.has('dbGet') and ('GetProcAddressW',7) not in m.calls and m.string(m.integer('failedAPI'))=='WLAN_Connect / PowerOn anchor'
 check('Mismatched named PowerOn anchor rejects ordinal before code read',wronganchor)
 def wrongcancel(m):
  m.writeint('workerThread',0);m.max_export_name=128;m.ordinal[8]+=4;m.call('entry');assert not m.integer('apiReady') and not m.has('dbGet') and ('GetProcAddressW',7) not in m.calls and m.string(m.integer('failedAPI'))=='WLAN_Connect / Cancel anchor'
 check('Mismatched named ConnectCancel anchor rejects candidate',wrongcancel)
 def wrongordinal(m):
  m.writeint('workerThread',0);m.max_export_name=128;m.ordinal[7]+=4;m.call('entry');assert not m.integer('apiReady') and not m.has('dbGet') and m.string(m.integer('failedAPI'))=='WLAN_Connect / layout'
 check('Incorrect Connect ordinal address fails relative-layout guard',wrongordinal)
 def badprologue(m):
  m.writeint('workerThread',0);m.max_export_name=128;m.uc.mem_write(m.connect_pointer+31,b'\xff');m.call('entry');assert not m.integer('apiReady') and not m.has('dbGet') and m.integer('lastError')==127 and m.string(m.integer('failedAPI'))=='WLAN_Connect / prologue'
 check('Modified final fingerprint byte rejects unknown ROM code',badprologue)
 def absentordinal(m):
  m.writeint('workerThread',0);m.max_export_name=128;m.ordinal[7]=0;m.call('entry');assert not m.integer('apiReady') and not m.has('dbGet') and m.string(m.integer('failedAPI'))=='WLAN_Connect / ordinal 7'
 check('Missing Connect ordinal safely blocks profile access',absentordinal)
 def runtimeerror(m):
  m.fail.add('connect');m.error=127;m.call('monitor',0);m.call('procedure',9,15,0,0);assert ('DrawTextW','Call: WLAN_Connect') in m.calls
 check('Native WLAN error 127 is labelled Call rather than Resolve',runtimeerror)
 def lookupgle(m):
  m.writeint('workerThread',0);m.max_export_name=128;m.lookup_error=87;m.call('entry');m.call('procedure',9,15,0,0);assert m.integer('nameLookupError')==87 and ('DrawTextW','Name lookup GLE: 87') in m.calls
 check('Named lookup actual OS error retained for diagnosis after fallback',lookupgle)
 return results
if __name__=='__main__':
 report={'scope':'Actual ARM PE; simulated CE/ROM API calls only. Physical AP authentication, DHCP, concurrency and ROM API behavior remain unverified. No device access.','sha256':hashlib.sha256((HERE/'generated/WiFiConnect.exe').read_bytes()).hexdigest(),'runs':[]}
 for base in (0x10000,0x210000):report['runs'].append({'image_base':hex(base),'cases':tests(base)})
 report['passed']=sum(len(x['cases']) for x in report['runs']);(HERE/'generated/connect-emulation-report.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
