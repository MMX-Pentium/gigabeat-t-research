"""Execute ARM PE against fake CE/COM/filesystem. No device access."""
from pathlib import Path
import json, struct
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import *
from build import ELF, BASE

HERE=Path(__file__).resolve().parent
REGS=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]
STOP,STUB,STACK,DATA=0x700000,0x710000,0x800000,0x900000
A,B=DATA,DATA+0x100
EXPORTS=['CoInitializeEx','CoUninitialize','PmcCreateMediaLibrary','FindOrCreateItem','AdjustItemForMtp','GetDiskFreeSpaceExW']

class Machine:
    def __init__(self,base):
        self.base=base;self.syms=ELF(HERE/'generated/export.elf').symbols()
        pe=pefile.PE(str(HERE/'generated/MtpExport.exe'));pe.relocate_image(base)
        self.uc=Uc(UC_ARCH_ARM,UC_MODE_ARM);self.uc.mem_map(base,(pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095)
        self.uc.mem_write(base,pe.get_memory_mapped_image())
        for addr,size in [(STOP,0x20000),(STACK,0x20000),(DATA,0x20000)]:self.uc.mem_map(addr,size)
        names={v:k for k,v in json.loads((HERE/'generated/build-report.json').read_text())['imports'].items()}
        self.apis={};self.dynamic={}
        for i,imp in enumerate(pe.DIRECTORY_ENTRY_IMPORT[0].imports):
            addr=STUB+4*i;self.apis[addr]=names[imp.ordinal];self.put(imp.address,addr)
        for i,name in enumerate(EXPORTS+['QI','Release','SetProperty','Relate']):
            addr=STUB+0x1000+i*4;self.dynamic[name]=addr;self.apis[addr]=name
        for obj in [A,B]:
            table=obj+0x400;self.put(obj,table)
            for offset,name in [(0,'QI'),(8,'Release'),(0x38,'SetProperty'),(0x4c,'Relate')]:self.put(table+offset,self.dynamic[name])
        self.calls=[];self.error=0;self.missing=set();self.qi_ok=True;self.lib_ok=True;self.absent_helper=False
        self.stop=False;self.available=0x70000000;self.enum={};self.next_handle=100;self.item=500
        self.find_result=1;self.adjust_result=0;self.copy_fail=set();self.dir_fail=set();self.signal_fail=False;self.com_fail=False;self.com_result=0;self.lookup_error=127;self.cancel_after_copy=False;self.root_relate_fail=False;self.property_fail=0;self.property_fail_name=None;self.parents={}
        self.fs={'\\Hard Disk':None,'\\Hard Disk\\nk.bin':12,'\\Hard Disk\\folder':None,'\\Hard Disk\\folder\\a.txt':3,
                 '\\Hard Disk2':None,'\\Hard Disk2\\normal.bin':9,'\\Hard Disk2\\MtpExport-old':None,
                 '\\Hard Disk2\\MtpExport-old\\secret.bin':99}
        self.write('window',9);self.write('stopEvent',22);self.uc.hook_add(UC_HOOK_CODE,self.hook)
    def address(self,n):return self.syms[n][0]+self.base-BASE
    def put(self,p,v):self.uc.mem_write(p,struct.pack('<I',v&0xffffffff))
    def write(self,n,v):self.put(self.address(n),v)
    def get(self,n):return struct.unpack('<I',self.uc.mem_read(self.address(n),4))[0]
    def string(self,p):
        if not p:return None
        assert p>65535,'GetProcAddress by ordinal forbidden'
        b=bytearray()
        for i in range(1024):
            c=bytes(self.uc.mem_read(p+i*2,2))
            if c==b'\0\0':return b.decode('utf-16le')
            b.extend(c)
        raise AssertionError('Unterminated string')
    def arg(self,n):return self.uc.reg_read(REGS[n]) if n<4 else struct.unpack('<I',self.uc.mem_read(self.uc.reg_read(UC_ARM_REG_SP)+4*(n-4),4))[0]
    def fd(self,p,path):
        size=self.fs[path];name=path.rsplit('\\',1)[-1];buf=bytearray(560)
        struct.pack_into('<I',buf,0,0x10 if size is None else 0)
        struct.pack_into('<II',buf,28,0 if size is None else size>>32,0 if size is None else size&0xffffffff)
        encoded=(name+'\0').encode('utf-16le');buf[40:40+len(encoded)]=encoded;self.uc.mem_write(p,bytes(buf))
    def hook(self,uc,addr,size,data):
        if addr==STOP:uc.emu_stop();return
        if addr not in self.apis:return
        n=self.apis[addr];a=[self.arg(i) for i in range(6)];r=1
        assert uc.reg_read(UC_ARM_REG_SP)%8==0,'unaligned '+n
        if n=='GetLastError':r=self.error
        elif n=='LoadLibraryW':
            s=self.string(a[0]);self.calls.append((n,s));r=0 if self.absent_helper and s.endswith('mlHelper.dll') else 44 if s.endswith('mlHelper.dll') else 55;self.error=126 if not r else 0
        elif n=='GetProcAddressW':
            s=self.string(a[1]);assert s in EXPORTS,s;self.calls.append((n,s));r=0 if s in self.missing else self.dynamic[s];self.error=self.lookup_error if not r else 0
        elif n=='CoInitializeEx':
            assert a[:2]==[0,0], 'CE COM requires NULL, COINIT_MULTITHREADED';self.calls.append((n,a[0],a[1]));r=0x80004005 if self.com_fail else self.com_result
        elif n=='CoUninitialize':self.calls.append((n,))
        elif n=='PmcCreateMediaLibrary':self.calls.append((n,));self.put(a[0],A if self.lib_ok else 0);r=0 if self.lib_ok else 0x80004005
        elif n=='QI':
            assert a[0]==A;assert bytes(uc.mem_read(a[1],16)).hex()=='ee1fc69c8552de45a3eabf3ca888fe8b'
            self.calls.append((n,A));self.put(a[2],B if self.qi_ok else 0);r=0 if self.qi_ok else 0x80004002
        elif n=='Release':assert a[0] in [A,B];self.calls.append((n,a[0]))
        elif n=='FindOrCreateItem':
            assert a[0]==A;assert a[2]==1;path=self.string(a[3]);assert a[4]==len((path+'\0').encode('utf-16le'))
            assert path.startswith('\\Hard Disk2\\MtpExport-'),path
            self.item+=1;self.put(a[5],self.item);self.calls.append((n,a[0],a[1],path,self.item));r=self.find_result
        elif n=='SetProperty':
            assert a[0]==B;assert a[2] in [2,0x19];s=self.string(a[3]);assert a[4]==len((s+'\0').encode('utf-16le'));self.calls.append((n,B,a[1],a[2],s));r=0x80004005 if a[2]==self.property_fail and (self.property_fail_name is None or s==self.property_fail_name) else 0
        elif n=='Relate':
            assert a[0]==B and a[2]==4;self.calls.append((n,B,a[1],a[3]));self.parents[a[1]]=a[3];r=0x80004005 if a[3]==0 and self.root_relate_fail else 0
        elif n=='AdjustItemForMtp':
            assert a[0]==A;opts=struct.unpack('<9I',uc.mem_read(a[2],36));assert opts[6]==1
            if self.parents.get(a[1])==0:assert opts[0]==0x21 and opts[1]==0xffffffff and sum(opts)==0x100000021
            else:assert opts[0]==0x20 and sum(opts)==0x21
            self.calls.append((n,A,a[1],opts));r=self.adjust_result
        elif n=='GetDiskFreeSpaceExW':assert self.string(a[0])=='\\Hard Disk2';uc.mem_write(a[1],struct.pack('<Q',self.available));self.calls.append((n,))
        elif n=='CreateDirectoryW':
            s=self.string(a[0]);assert s.startswith('\\Hard Disk2\\MtpExport-');self.calls.append((n,s))
            if s in self.fs or s in self.dir_fail:r=0;self.error=183 if s in self.fs else 5
            else:self.fs[s]=None;self.error=0
        elif n=='FindFirstFileW':
            s=self.string(a[0]);self.calls.append((n,s))
            if s.endswith('\\*'):
                prefix=s[:-1];paths=[p for p in self.fs if p.startswith(prefix) and '\\' not in p[len(prefix):]]
            else:paths=[s] if s in self.fs else []
            if not paths:r=0xffffffff;self.error=2
            else:self.next_handle+=1;r=self.next_handle;self.enum[r]=paths[1:];self.fd(a[1],paths[0]);self.error=0
        elif n=='FindNextFileW':
            paths=self.enum[a[0]]
            if paths:self.fd(a[1],paths.pop(0));self.error=0
            else:r=0;self.error=18
        elif n=='FindClose':self.calls.append((n,a[0]))
        elif n=='CopyFileW':
            src,dst=self.string(a[0]),self.string(a[1]);assert not src.startswith('\\Hard Disk2\\MtpExport-');assert dst.startswith('\\Hard Disk2\\MtpExport-') and src!=dst and a[2]==1
            self.calls.append((n,src,dst))
            if src in self.copy_fail:r=0;self.error=5
            else:assert dst not in self.fs;self.fs[dst]=self.fs[src];self.error=0;self.stop=self.cancel_after_copy
        elif n=='WaitForSingleObject':self.calls.append((n,a[0],a[1]));r=0 if self.stop or a[0]==33 else 258
        elif n=='CreateEventW':
            title=self.string(a[3]);self.calls.append((n,title));r=66 if title=='PMC/Started' else 11 if title else 22
        elif n=='EventModify':self.calls.append((n,a[0],a[1]));self.stop=True;r=0 if self.signal_fail else 1;self.error=5 if self.signal_fail else self.error
        elif n=='GetTickCount':r=1000
        elif n=='GetModuleHandleW':r=77
        elif n=='CreateThread':self.calls.append((n,a[2]));r=33
        elif n=='GetMessageW':r=0
        elif n=='FindWindowW':r=0
        elif n=='GetSystemMetrics':r=240 if a[0]==0 else 320
        elif n=='CreateWindowExW':r=9
        elif n=='ExitThread':self.calls.append((n,a[0]));uc.emu_stop();return
        elif n in ['DeleteFileW','MoveFileW','RemoveDirectoryW','WriteFile','CreateFileW']:raise AssertionError('Original mutation '+n)
        else:self.calls.append((n,*a[:4]))
        uc.reg_write(UC_ARM_REG_R0,r&0xffffffff);uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
    def call(self,n,*args):
        self.uc.reg_write(UC_ARM_REG_SP,STACK+0x1f000);self.uc.reg_write(UC_ARM_REG_LR,STOP)
        for i,reg in enumerate(REGS):self.uc.reg_write(reg,args[i] if i<len(args) else 0)
        for i,v in enumerate(args[4:]):self.put(STACK+0x1f000+4*i,v)
        self.uc.emu_start(self.address(n),STOP+4,count=3000000)
        assert self.uc.reg_read(UC_ARM_REG_PC) in [STOP,*self.apis],'instruction limit'
    def has(self,n):return [c for c in self.calls if c[0]==n]

def tests(base):
    out=[]
    def check(name,fn):m=Machine(base);fn(m);out.append(name)
    def absent(m):
        m.absent_helper=True;m.call('run');assert not m.has('PmcCreateMediaLibrary') and not m.has('CreateDirectoryW') and not m.has('EventModify');assert m.get('lastError')==126
    check('Missing helper fails without DB/files/startup signal',absent)
    def export_missing(m):
        m.missing.add('FindOrCreateItem');m.call('run');assert not m.has('PmcCreateMediaLibrary') and not m.has('EventModify');assert m.get('lastError')==127
    check('Missing named export fails closed (no ordinal fallback)',export_missing)
    for name in EXPORTS:
        def individual(m,name=name):
            m.missing.add(name);m.call('run');assert not m.has('PmcCreateMediaLibrary') and not m.has('EventModify') and not m.has('CreateDirectoryW');assert m.get('lastError')==127
        check('Required named export missing: '+name,individual)
    def com_failure(m):
        m.com_fail=True;m.call('run');assert not m.has('PmcCreateMediaLibrary') and not m.has('CoUninitialize') and not m.has('EventModify')
    check('Failed COM initialization neither uses DB nor uninitializes unsuccessful COM',com_failure)
    def lookup_87(m):
        m.missing.add('CoInitializeEx');m.lookup_error=87;m.call('run')
        assert m.get('lastError')==87 and m.string(m.get('lastApi'))=='Find: CoInitializeEx'
        assert not m.has('CoInitializeEx') and not m.has('PmcCreateMediaLibrary')
    check('Lookup error87 is labelled Find and never invokes COM',lookup_87)
    def com_already(m):
        m.com_result=1;m.call('run');assert m.get('completed')==1 and len(m.has('CoUninitialize'))==1
    check('S_FALSE from COM still balances exactly one CoUninitialize',com_already)
    def lib_failure(m):
        m.lib_ok=False;m.call('run');assert not m.has('QI') and not m.has('CreateDirectoryW') and not m.has('EventModify') and m.has('CoUninitialize')
    check('Failed media library initialization fails closed and releases COM',lib_failure)
    def bad_qi(m):
        m.qi_ok=False;m.call('run');assert m.has('QI') and not m.has('FindOrCreateItem') and not m.has('CreateDirectoryW') and not m.has('EventModify');assert m.has('Release')==[('Release',A)]
    check('Unsupported exact IID rejects COM before mutations',bad_qi)
    def success(m):
        m.call('run');assert m.get('copied')==1 and m.get('completed')==1
        assert m.has('CopyFileW')[0][1]=='\\Hard Disk\\nk.bin';assert {c[1] for c in m.has('Release')}=={A,B}
        assert m.has('EventModify')==[('EventModify',66,3)]
        pos=next(i for i,c in enumerate(m.calls) if c[0]=='EventModify');assert any(c[0]=='AdjustItemForMtp' for c in m.calls[:pos])
    check('Native helper pointer A and checked vtable pointer B stay separate; snapshot nk published before signal',success)
    def root_parent(m):
        m.call('run');root=m.has('FindOrCreateItem')[0][4]
        assert ('Relate',B,root,0) in m.has('Relate')
        options=next(c[3] for c in m.has('AdjustItemForMtp') if c[2]==root)
        assert options[0]==0x21 and options[1]==0xffffffff and options[6]==1
        assert all(c[3][0]==0x20 for c in m.has('AdjustItemForMtp') if c[2]!=root)
    check('Root explicitly relates to parent zero and overrides OI parent sentinel; children retain protection only',root_parent)
    def root_failed(m):
        m.root_relate_fail=True;m.call('run');assert m.get('failed')==1 and not m.has('CopyFileW') and not m.has('AdjustItemForMtp') and not m.has('EventModify') and m.get('completed')==0
        assert m.string(m.get('failureApi'))=='DB Relate root (0)' and m.get('failureItem')==501
    check('Failed native root relation prevents publication and PMC signal',root_failed)
    def find_failure(m):
        m.find_result=0x80004005;m.call('run');assert m.get('stage')==3 and m.get('failed')==1
        assert m.string(m.get('failureApi'))=='DB FindOrCreateItem' and m.get('failureError')==0x80004005
        assert not m.has('SetProperty') and not m.has('CopyFileW') and not m.has('EventModify')
    check('Root FindOrCreate failure identifies the real API before copy',find_failure)
    for prop,label in [(2,'DB SetProperty name (2)'),(25,'DB SetProperty title (25)')]:
        def property_failure(m,prop=prop,label=label):
            m.property_fail=prop;m.call('run');assert m.get('failed')==1 and m.get('stage')==3
            assert m.string(m.get('failureApi'))==label and m.get('failureItem')==501
            assert not m.has('Relate') and not m.has('EventModify')
        check('Root property failure labelled '+str(prop),property_failure)
    def adjust_failure(m):
        m.adjust_result=0x80004005;m.call('run');assert m.get('failed')==1 and m.get('stage')==3
        assert m.string(m.get('failureApi'))=='DB Adjust root' and m.get('failureItem')==501
        assert not m.has('CopyFileW') and not m.has('EventModify')
    check('Root Adjust failure is not mislabelled as directory creation',adjust_failure)
    def preserved_failure(m):
        m.copy_fail.add('\\Hard Disk\\nk.bin');m.write('mode',1);m.call('run');assert m.get('completed')==1
        assert m.string(m.get('lastApi'))=='Signal PMC/Started'
        assert m.string(m.get('failureApi'))=='CopyFileW' and m.get('failureError')==5
    check('Later success retains a coherent error code and operation pair',preserved_failure)
    def first_failure(m):
        m.copy_fail.add('\\Hard Disk\\nk.bin');m.property_fail=2;m.property_fail_name='a.txt';m.write('mode',1);m.call('run')
        assert m.get('failed')==2 and m.get('lastError')==0x80004005
        assert m.string(m.get('failureApi'))=='CopyFileW' and m.get('failureError')==5 and m.get('failureItem')==502
    check('First failure is retained even after another API fails',first_failure)


    def both(m):
        m.write('mode',3);m.call('run');assert m.get('copied')==3 and m.get('skipped')>=2
        paths=[c[1] for c in m.has('CopyFileW')];assert set(paths)=={'\\Hard Disk\\nk.bin','\\Hard Disk\\folder\\a.txt','\\Hard Disk2\\normal.bin'}
        assert any(c[2]==8 for c in m.has('FindOrCreateItem'));assert any(c[4]=='a.txt' for c in m.has('SetProperty'))
    check('Both directory trees recurse, names preserved; current/previous snapshots excluded',both)
    def case_skip(m):
        m.fs['\\Hard Disk2\\mTpExPoRt-OLD']=None;m.fs['\\Hard Disk2\\mTpExPoRt-OLD\\secret.bin']=500
        m.write('mode',2);m.call('run');assert len(m.has('CopyFileW'))==1 and m.has('CopyFileW')[0][1]=='\\Hard Disk2\\normal.bin'
    check('Snapshot directory exclusion is case insensitive',case_skip)
    def copy_failure(m):
        m.copy_fail.add('\\Hard Disk\\nk.bin');m.call('run');assert m.get('failed')==1 and m.get('copied')==0 and not m.has('EventModify')
    check('Failed file copy never registers or signals completion',copy_failure)
    def failed_budget(m):
        m.fs['\\Hard Disk\\nk.bin']=0x20000000;m.copy_fail.add('\\Hard Disk\\nk.bin');m.write('mode',3);m.call('run')
        assert len(m.has('CopyFileW'))==1 and m.get('bytesCopied')==0x20000000 and m.get('budgetStop')==1
        assert not any(c[0]=='CreateDirectoryW' and c[1].endswith('\\Hard Disk2') for c in m.calls)
    check('Failed copy consumes full attempt budget and stops later volume',failed_budget)
    def stopped_tree(m):
        m.fs['\\Hard Disk\\nk.bin']=0x20000001;m.write('mode',1);m.call('run')
        assert m.get('budgetStop')==1 and not m.has('CopyFileW')
        assert not any(c[0]=='CreateDirectoryW' and c[1].endswith('\\folder') for c in m.calls)
    check('Capacity rejection stops subsequent directory creation',stopped_tree)
    def big(m):
        m.fs['\\Hard Disk\\nk.bin']=1<<32;m.call('run');assert not m.has('CopyFileW') and not m.has('EventModify') and m.get('skipped')==1
    check('4 GiB file skipped before copy',big)
    def cap(m):
        m.fs['\\Hard Disk\\nk.bin']=0x20000001;m.call('run');assert not m.has('CopyFileW') and m.get('lastError')==223 and not m.has('EventModify')
    check('512 MiB cap enforced before copy',cap)
    def space(m):
        m.available=0x01000000+11;m.call('run');assert not m.has('CopyFileW') and m.get('lastError')==112
    check('16 MiB reserve enforced before copy',space)
    def existing(m):
        m.find_result=0;m.call('run');assert not m.has('SetProperty') and not m.has('AdjustItemForMtp') and not m.has('EventModify')
        assert m.string(m.get('lastApi'))=='DB existing item; skipped' and m.get('lastError')==183
    check('Existing record is never changed',existing)
    def collision(m):
        m.fs['\\Hard Disk2\\MtpExport-1000']=None;m.call('run');assert m.has('CreateDirectoryW')[1][1].endswith('MtpExport-1001') and m.get('completed')==1
    check('Existing snapshot directory is preserved; next unique session chosen',collision)
    def adjust_failure(m):
        m.adjust_result=0x80004005;m.call('run');assert m.get('copied')==0 and not m.has('EventModify') and m.get('failed')==1
    check('Metadata adjustment failure prevents completion signal',adjust_failure)
    def partial(m):
        m.write('mode',1);m.copy_fail.add('\\Hard Disk\\nk.bin');m.call('run');assert m.get('failed')==1 and m.get('copied')==1 and m.get('completed')==1
    check('Partial export retains failure count and publishes successfully copied files',partial)
    def cancelled(m):
        m.stop=True;m.call('run');assert not m.has('CopyFileW') and not m.has('EventModify')
    check('Preexisting stop request prevents source copy and startup signal',cancelled)
    def partial_cancel(m):
        m.cancel_after_copy=True;m.write('mode',1);m.call('run');assert len(m.has('CopyFileW'))==1 and not m.has('EventModify') and m.get('completed')==0
    check('Cancellation after one file preserves partial output without startup signal',partial_cancel)
    def signal_failure(m):
        m.signal_fail=True;m.call('run');assert m.get('copied')==1 and m.get('completed')==0 and m.get('lastError')==5
    check('Startup EventModify failure is not reported completed',signal_failure)
    def hide(m):
        m.call('procedure',9,0x100,8,0);assert m.has('ShowWindow')[0][1:3]==(9,0) and not m.has('EventModify') and not m.has('DestroyWindow')
    check('Back hides without stopping worker',hide)
    def stop(m):
        m.write('worker',33);m.write('running',1);m.call('procedure',9,0x100,0xb3,0);assert m.has('EventModify') and not m.has('DestroyWindow')
        m.call('procedure',9,0x8001,0,0);assert m.has('DestroyWindow')
    check('Play signals worker; window destruction waits for finished message',stop)
    def join(m):
        m.write('worker',33);m.call('entry');assert ('WaitForSingleObject',33,0xffffffff) in m.has('WaitForSingleObject')
        calls=m.calls;wi=next(i for i,c in enumerate(calls) if c==('WaitForSingleObject',33,0xffffffff));cl=next(i for i,c in enumerate(calls) if c[0]=='CloseHandle' and c[1]==33);assert wi<cl
    check('UI exit joins worker before closing handle',join)
    return out

if __name__=='__main__':
    results=[{'base':hex(base),'cases':tests(base)} for base in [0x10000,0x210000]]
    report={'passed':sum(len(r['cases']) for r in results),'runs':results,'limitations':'Native ROM API, actual thread scheduling, USB/MTP/WPD and MET802 ABI compatibility unverified. No device access.'}
    (HERE/'generated/test-report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report,indent=2))
