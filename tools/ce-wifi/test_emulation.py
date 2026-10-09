"""Run WiFiHold ARM PE against simulated CE APIs; never accesses a device."""
from pathlib import Path
import hashlib, json, struct
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC
from build import ELF, BASE

HERE = Path(__file__).resolve().parent
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
STOP, STUB, STACK = 0x700000, 0x710000, 0x800000
DYNAMIC = {
    '?WLAN_GetPowerStatus@@YAHPAH@Z': 'power',
    '?WLAN_GetConnectStatus@@YAHPAHPAG@Z': 'connect',
    '?WLAN_GetLastError@@YAIXZ': 'apiError',
    '?WLAN_PowerOn@@YAHXZ': 'powerOn',
}
FIELDS = ['powerValid','power','linkValid','link','requests','lastError','route','ready']

class Machine:
    def __init__(self, base):
        self.base = base
        self.syms = ELF(HERE/'generated/wifi.elf').symbols()
        pe = pefile.PE(str(HERE/'generated/WiFiHold.exe')); pe.relocate_image(base)
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        self.uc.mem_map(base, (pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095)
        self.uc.mem_write(base, pe.get_memory_mapped_image())
        self.uc.mem_map(STOP, 0x20000); self.uc.mem_map(STACK, 0x20000)
        names = {v:k for k,v in json.loads((HERE/'generated/build-report.json').read_text())['imports'].items()}
        self.apis = {}
        for i, imp in enumerate(pe.DIRECTORY_ENTRY_IMPORT[0].imports):
            addr = STUB+i*4; self.apis[addr] = names[imp.ordinal]
            self.uc.mem_write(imp.address,struct.pack('<I',addr))
        self.dynamic = {}
        for i,(export,role) in enumerate(DYNAMIC.items()):
            addr = STUB+0x1000+i*4; self.dynamic[export] = addr; self.apis[addr] = role
        self.calls = []; self.error=0; self.power=0; self.link=0
        self.power_ok=True; self.connect_ok=True; self.on_ok=True
        self.broker=0; self.broker_result=0; self.wlan_error=42
        self.waits=[0]; self.stop_set=False; self.worker_done=False
        self.duplicate=False; self.missing=set(); self.load_ok=True; self.worker_ok=True
        self.zero_wait=None; self.on_changes_power=False
        self.message_result=0
        self.uc.hook_add(UC_HOOK_CODE,self.hook)
    def address(self,name): return self.syms[name][0]+self.base-BASE
    def writeint(self,name,value): self.uc.mem_write(self.address(name),struct.pack('<I',value))
    def integer(self,name): return struct.unpack('<I',self.uc.mem_read(self.address(name),4))[0]
    def state(self): return dict(zip(FIELDS,struct.unpack('<8I',self.uc.mem_read(self.address('state'),32))))
    def string(self,p):
        if not p:return None
        b=bytearray()
        for i in range(1024):
            ch=bytes(self.uc.mem_read(p+i*2,2))
            if ch==b'\0\0':return b.decode('utf-16le')
            b.extend(ch)
        raise AssertionError('Unterminated UTF-16')
    def arg(self,n):
        return self.uc.reg_read(REGS[n]) if n<4 else struct.unpack('<I',self.uc.mem_read(self.uc.reg_read(UC_ARM_REG_SP)+(n-4)*4,4))[0]
    def init_worker(self):
        for variable,export in zip(('getPower','getConnect','apiError','powerOn'),DYNAMIC):self.writeint(variable,self.dynamic[export])
        self.writeint('window',9);self.writeint('stopEvent',22);self.writeint('workerThread',33)
    def hook(self,uc,addr,size,data):
        if addr==STOP:uc.emu_stop();return
        if addr not in self.apis:return
        name=self.apis[addr];ret=1
        assert uc.reg_read(UC_ARM_REG_SP)%8==0, f'Unaligned public ABI call {name}'
        args=tuple(self.arg(i) for i in range(4))
        if name in ('power','connect'):
            self.calls.append((name,*args))
            assert args[0] and args[0]%4==0, 'WLAN int output pointer ABI'
            if name=='connect':assert args[1] and args[1]%2==0, 'WLAN UTF-16 SSID pointer ABI'
            uc.mem_write(args[0],struct.pack('<I',self.power if name=='power' else self.link))
            if name=='connect':uc.mem_write(args[1],b'\0\0')
            ret=int(self.power_ok if name=='power' else self.connect_ok)
        elif name=='apiError':self.calls.append((name,));ret=self.wlan_error
        elif name=='powerOn':
            self.calls.append((name,));ret=int(self.on_ok)
            if self.on_ok and self.on_changes_power:self.power=1
        elif name=='GetLastError':ret=self.error
        elif name=='FindWindowW':
            title=self.string(args[1]);klass=self.string(args[0]);self.calls.append((name,klass,title))
            ret=self.broker if title=='tsbStartWnd' else 9 if klass=='WiFiHoldClass' else 0
        elif name=='SendMessageW':self.calls.append((name,*args));ret=self.broker_result
        elif name=='WaitForSingleObject':
            self.calls.append((name,args[0],args[1]))
            if args[0]==33:self.worker_done=True;ret=0
            elif args[1]==0:ret=self.zero_wait if self.zero_wait is not None else 0 if self.stop_set else 258
            else:ret=self.waits.pop(0) if self.waits else 0
        elif name=='CreateEventW':
            title=self.string(args[3]);self.calls.append((name,args[1],args[2],title))
            self.error=183 if self.duplicate and title else 0;ret=11 if title else 22
        elif name=='EventModify':self.calls.append((name,args[0],args[1]));self.stop_set=True
        elif name=='CreateThread':
            self.calls.append((name,args[2],args[3],self.arg(4)));ret=33 if self.worker_ok else 0
        elif name=='LoadLibraryW':
            self.calls.append((name,self.string(args[0])));ret=44 if self.load_ok else 0
            if not self.load_ok:self.error=126
        elif name=='GetProcAddressW':
            export=self.string(args[1]);self.calls.append((name,args[0],export))
            assert export in DYNAMIC,'Unexpected dynamic ABI export '+export
            ret=0 if export in self.missing else self.dynamic[export]
        elif name=='GetSystemMetrics':ret=240 if args[0]==0 else 320
        elif name=='CreateWindowExW':ret=9
        elif name=='GetMessageW':ret=self.message_result
        elif name=='ExitThread':self.calls.append((name,args[0]));uc.emu_stop();return
        elif name in ('PostMessageW','ShowWindow','DestroyWindow','CloseHandle','FreeLibrary','DeleteObject','PostQuitMessage','SetForegroundWindow','SetFocus','InvalidateRect'):
            self.calls.append((name,*args))
            if name=='FreeLibrary' and self.integer('workerThread'):assert self.worker_done,'WLAN library unloaded before join'
        uc.reg_write(UC_ARM_REG_R0,ret&0xffffffff);uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
    def call(self,function,*args):
        self.uc.reg_write(UC_ARM_REG_SP,STACK+0x1f000);self.uc.reg_write(UC_ARM_REG_LR,STOP)
        for i,r in enumerate(REGS):self.uc.reg_write(r,args[i] if i<len(args) else 0)
        self.uc.emu_start(self.address(function),STOP+4,count=1000000)
        assert self.uc.reg_read(UC_ARM_REG_PC) in (STOP,*self.apis),'Instruction budget exceeded'
    def has(self,name):return [c for c in self.calls if c[0]==name]

def tests(base):
    results=[]
    def check(name,fn):
        m=Machine(base);m.init_worker();fn(m);results.append(name)
    def off_broker(m):
        m.broker=90;m.call('monitor',0)
        assert m.has('SendMessageW')==[('SendMessageW',90,0x401,0,0)]
        assert not m.has('powerOn') and m.state()['route']==1 and m.state()['requests']==1
    check('Valid power OFF uses tsbStart message 0x401 before direct API',off_broker)
    def off_direct(m):
        m.call('monitor',0);assert len(m.has('powerOn'))==1 and m.state()['route']==2
        assert m.state()['power']==0 and m.state()['ready']==1
    check('Missing broker uses WLAN_PowerOn and publishes pre-request power',off_direct)
    def on_unlinked(m):
        m.power=1;m.link=0;m.call('monitor',0)
        assert not m.has('powerOn') and not m.has('SendMessageW') and m.state()['requests']==0
    check('Power ON with disconnected link never forces reconnect',on_unlinked)
    def failed_power(m):
        m.power_ok=False;m.call('monitor',0)
        assert not m.has('powerOn') and not m.has('SendMessageW')
        assert m.state()['powerValid']==0 and m.state()['lastError']==42
    check('Failed power query records error and never turns power ON',failed_power)
    def failed_link(m):
        m.power=1;m.connect_ok=False;m.call('monitor',0)
        assert m.state()['powerValid']==1 and m.state()['linkValid']==0 and m.state()['lastError']==42
    check('Failed link query preserves valid power and records error',failed_link)
    def failed_on(m):
        m.on_ok=False;m.call('monitor',0);assert m.state()['lastError']==42
    check('Direct ON failure records WLAN error',failed_on)
    def failed_broker(m):
        m.broker=90;m.broker_result=1;m.call('monitor',0)
        assert m.state()['lastError']==1 and not m.has('powerOn')
    check('Broker error is recorded without bypassing existing broker',failed_broker)
    def stop_before(m):
        m.stop_set=True;m.call('monitor',0)
        assert not m.has('power') and m.has('PostMessageW')[-1][2]==0x8001
    check('Stop event before poll exits worker without touching WLAN',stop_before)
    def hide(m):
        m.call('procedure',9,0x100,8,0)
        assert m.has('ShowWindow')[0][1:3]==(9,0)
        assert not m.has('EventModify') and not m.has('DestroyWindow')
    check('Back hides window while worker remains active',hide)
    def stop_ui(m):
        m.call('procedure',9,0x100,0xb3,0)
        assert m.has('EventModify')[0][1:3]==(22,3) and not m.has('DestroyWindow')
        m.call('procedure',9,0x8001,0,0);assert len(m.has('DestroyWindow'))==1
    check('Play signals stop; window destruction waits for worker completion message',stop_ui)
    def close(m):
        m.call('procedure',9,16,0,0);assert m.has('EventModify') and not m.has('DestroyWindow')
    check('Window close also requests orderly worker stop',close)
    def entry(m):
        m.call('entry')
        assert m.has('LoadLibraryW')==[('LoadLibraryW','\\Windows\\WLANLib.dll')]
        assert [c[2] for c in m.has('GetProcAddressW')]==list(DYNAMIC)
        assert m.has('CreateThread')[0][1]==m.address('monitor')
        wait=next(i for i,c in enumerate(m.calls) if c[0]=='WaitForSingleObject' and c[1]==33)
        free=next(i for i,c in enumerate(m.calls) if c[0]=='FreeLibrary')
        assert wait<free and m.has('WaitForSingleObject')[-1][2]==0xffffffff
    check('Entry resolves exact mangled wide names; joins worker before unload',entry)
    def duplicate(m):
        m.duplicate=True;m.call('entry')
        assert m.has('PostMessageW')[0][2]==0x8002 and not m.has('LoadLibraryW') and not m.has('CreateThread')
        assert m.has('ExitThread')==[('ExitThread',0)]
    check('Second instance asks existing window to show and immediately exits',duplicate)
    def absent(m):
        m.writeint('workerThread',0);m.writeint('getPower',0);m.writeint('getConnect',0);m.writeint('apiError',0);m.writeint('powerOn',0)
        m.missing.add(next(iter(DYNAMIC)));m.call('entry')
        assert not m.has('CreateThread') and m.state()['lastError']==127
    check('Missing WLAN export prevents worker creation and reports 127',absent)
    def failed_wait(m):
        m.zero_wait=0xffffffff;m.error=6;m.call('monitor',0)
        assert not m.has('power') and not m.has('powerOn') and m.state()['lastError']==6
        assert m.has('PostMessageW')[-1][2]==0x8001
    check('Failed initial stop-event wait exits without touching WLAN',failed_wait)
    def failed_later_wait(m):
        m.waits=[0xffffffff];m.error=6;m.call('monitor',0)
        assert m.state()['lastError']==6 and len(m.has('power'))==1
    check('Failed timed stop-event wait records error and exits worker',failed_later_wait)
    def restored(m):
        m.waits=[258,0];m.on_changes_power=True;m.call('monitor',0)
        assert len(m.has('power'))==2 and len(m.has('powerOn'))==1
        assert m.state()['power']==1 and m.state()['requests']==1
    check('Second poll observes restored power without repeated ON request',restored)
    def missing_dll(m):
        for n in ('getPower','getConnect','apiError','powerOn','workerThread'):m.writeint(n,0)
        m.load_ok=False;m.error=126;m.call('entry')
        assert not m.has('CreateThread') and not m.has('GetProcAddressW') and not m.has('FreeLibrary')
        assert m.state()['lastError']==126
    check('Missing WLAN DLL reports error and never creates worker',missing_dll)
    return results

if __name__=='__main__':
    report={'scope':'Actual ARM PE with simulated CE APIs. ROM API behavior, real scheduling and physical WLAN are not verified.',
            'sha256':hashlib.sha256((HERE/'generated/WiFiHold.exe').read_bytes()).hexdigest(),'runs':[]}
    for base in (0x10000,0x210000):
        cases=tests(base);report['runs'].append({'image_base':hex(base),'passed':len(cases),'cases':cases})
    (HERE/'generated/emulation-report.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(report,indent=2))
