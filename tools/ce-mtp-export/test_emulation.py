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
EXPORTS=['CoInitializeEx','CoUninitialize','PmcCreateMediaLibrary','FindOrCreateItem','AdjustItemForMtp','GetDiskFreeSpaceExW','CeEnumDBVolumes']
OPTIONAL=['CeMountDBVolEx','CeUnmountDBVol']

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
        for i,name in enumerate(EXPORTS+OPTIONAL+['QI','Release','SetProperty','Relate','DBInitialize','DBClose']):
            addr=STUB+0x1000+i*4;self.dynamic[name]=addr;self.apis[addr]=name
        for obj in [A,B]:
            table=obj+0x400;self.put(obj,table)
            for offset,name in [(0,'QI'),(8,'Release'),(0xc,'DBInitialize'),(0x10,'DBClose'),(0x38,'SetProperty'),(0x4c,'Relate')]:self.put(table+offset,self.dynamic[name])
        self.calls=[];self.error=0;self.missing=set();self.qi_ok=True;self.lib_ok=True;self.absent_helper=False
        self.stop=False;self.available=0x70000000;self.enum={};self.next_handle=100;self.item=500
        self.find_result=1;self.adjust_result=0;self.copy_fail=set();self.dir_fail=set();self.signal_fail=False;self.com_fail=False;self.com_result=0;self.lookup_error=127;self.cancel_after_copy=False;self.root_relate_fail=False;self.property_fail=0;self.property_fail_name=None;self.parents={}
        self.fs={'\\Hard Disk':None,'\\Hard Disk\\nk.bin':12,'\\Hard Disk\\folder':None,'\\Hard Disk\\folder\\a.txt':3,
                 '\\Hard Disk2':None,'\\Hard Disk2\\normal.bin':9,'\\Hard Disk2\\MtpExport-old':None,
                 '\\Hard Disk2\\MtpExport-old\\secret.bin':99}
        self.dbpath='\\Hard Disk2\\MediaLibrary.edb';self.fs[self.dbpath]=32
        self.content={self.dbpath:bytes(range(32))};self.handles={};self.lock=False;self.dbopen=False
        self.registry={'MediaLibrary':'{f1061ec9-aa03-4350-b0b3-020218d700c4}','MediaRoot':'\\Hard Disk2'}
        self.regtype=1;self.enum_error=259;self.mounted=False;self.enum_forever=False;self.mutex_wait=0
        self.io_failure=None;self.corrupt=False;self.extra_eof=False;self.close_failure=False;self.init_result=0;self.init_deletes=False;self.db_close_result=0;self.restore_fail=False;self.cancel_backup=False
        self.short_read=False;self.short_write=False;self.reopen_fail=False;self.rewind_fail=False;self.fail_source_open=False
        self.rename_fail=False;self.recovery_corrupt=False;self.init_changes=False
        self.restore_rename_fail=False;self.restore_flush_fail=False;self.restore_close_fail=False;self.mount_path=None;self.mounted_after=0
        self.engine_loaded=True;self.mount_error=2;self.mount_success=False;self.unmount_fail=False;self.unmount_error=5;self.probe_guid=(0x12345ff,0,0,0);self.probe_exists=False;self.probe_attr_error=None;self.mount_stale=False;self.repeat_enum50=False;self.midlist50=False;self.afterload_mounted=False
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
        elif n=='SetLastError':self.error=a[0];self.calls.append((n,a[0]))
        elif n=='LoadLibraryW':
            s=self.string(a[0]);self.calls.append((n,s));r=0 if self.absent_helper and s.endswith('mlHelper.dll') else 44 if s.endswith('mlHelper.dll') else 55;self.error=126 if not r else 0
        elif n=='GetProcAddressW':
            s=self.string(a[1]);assert s in EXPORTS+OPTIONAL,s;self.calls.append((n,s));r=0 if s in self.missing else self.dynamic[s];self.error=self.lookup_error if not r else 0
        elif n=='CoInitializeEx':
            assert a[:2]==[0,0], 'CE COM requires NULL, COINIT_MULTITHREADED';self.calls.append((n,a[0],a[1]));r=0x80004005 if self.com_fail else self.com_result
        elif n=='CoUninitialize':self.calls.append((n,))
        elif n=='PmcCreateMediaLibrary':self.calls.append((n,));self.put(a[0],A if self.lib_ok else 0);r=0 if self.lib_ok else 0x80004005
        elif n=='QI':
            assert a[0]==A;assert bytes(uc.mem_read(a[1],16)).hex()=='ee1fc69c8552de45a3eabf3ca888fe8b'
            self.calls.append((n,A));self.put(a[2],B if self.qi_ok else 0);r=0 if self.qi_ok else 0x80004002
        elif n=='Release':assert a[0] in [A,B];self.calls.append((n,a[0]))
        elif n=='FindOrCreateItem':
            assert self.dbopen and self.lock,'DB item creation before guarded init'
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
            src,dst=self.string(a[0]),self.string(a[1]);assert src!=dst and a[2]==1
            if dst==self.dbpath+'.restore.partial':
                assert src.endswith('\\MediaLibrary.before.edb') and self.get('backupVerified')==1 and dst not in self.fs and self.dbpath not in self.fs and self.lock and not self.handles
                self.calls.append(('RecoveryCopy',src,dst));r=0 if self.restore_fail else 1
                if r:self.fs[dst]=self.fs[src];self.content[dst]=self.content[src]
                if r and self.recovery_corrupt:self.content[dst]=b'X'+self.content[dst][1:]
                self.error=5 if not r else 0
            else:
                assert not src.startswith('\\Hard Disk2\\MtpExport-') and dst.startswith('\\Hard Disk2\\MtpExport-') and src!=self.dbpath
                self.calls.append((n,src,dst))
                if src in self.copy_fail:r=0;self.error=5
                else:assert dst not in self.fs;self.fs[dst]=self.fs[src];self.error=0;self.stop=self.cancel_after_copy
        elif n=='WaitForSingleObject':
            self.calls.append((n,a[0],a[1]));r=self.mutex_wait if a[0]==88 else 0 if self.stop or a[0]==33 else 258
            if a[0]==88 and r in [0,0x80]:self.lock=True
        elif n=='CreateMutexW':assert self.string(a[2])=='PMC/MediaLibraryInit';self.calls.append((n,));r=88
        elif n=='ReleaseMutex':assert self.lock;self.calls.append((n,));self.lock=False
        elif n=='RegOpenKeyExW':
            assert self.lock;self.calls.append((n,self.string(a[1])));self.put(a[4],99);r=0
        elif n=='RegQueryValueExW':
            key=self.string(a[1]);self.calls.append((n,key));s=self.registry.get(key)
            if s is None:r=2
            else:
                raw=(s+'\0').encode('utf-16le');assert len(raw)<=struct.unpack('<I',uc.mem_read(a[5],4))[0];uc.mem_write(a[4],raw);self.put(a[3],self.regtype);self.put(a[5],len(raw));r=0
        elif n=='RegCloseKey':r=0
        elif n=='CeEnumDBVolumes':
            guid=bytes(uc.mem_read(a[0],16));assert a[2]==260
            if guid==struct.pack('<4I',255,0,0,0):
                self.calls.append((n,'start'))
            if not self.engine_loaded or self.repeat_enum50:r=0;self.error=50
            elif self.midlist50:
                if guid==struct.pack('<4I',255,0,0,0):uc.mem_write(a[1],('\\Other.edb\0').encode('utf-16le'));self.put(a[0],1)
                else:r=0;self.error=50
            elif self.mounted or self.enum_forever or self.mount_path or (self.mounted_after and len(self.has(n))>=self.mounted_after):
                s=self.mount_path or (self.dbpath if self.mounted or self.mounted_after else '\\Other.edb');uc.mem_write(a[1],(s+'\0').encode('utf-16le'));self.put(a[0],1)
            else:r=0;self.error=self.enum_error
        elif n=='CeMountDBVolEx':
            p=self.string(a[1]);assert p==self.string(self.address('snapshot'))+'\\__edb_probe__.edb' and p!=self.dbpath
            assert a[2:4]==[0,3] and bytes(uc.mem_read(a[0],16))==struct.pack('<4I',255,0,0,0) and self.lock
            self.calls.append((n,p,a[3]));self.engine_loaded=True
            if self.afterload_mounted:self.mounted=True
            r=1 if self.mount_success else 0
            if r:uc.mem_write(a[0],struct.pack('<4I',*self.probe_guid))
            if not self.mount_stale:self.error=self.mount_error
        elif n=='CeUnmountDBVol':
            assert bytes(uc.mem_read(a[0],16))==struct.pack('<4I',*self.probe_guid)
            self.calls.append((n,));r=0 if self.unmount_fail else 1;self.error=self.unmount_error if not r else self.error
        elif n=='CreateFileW':
            p=self.string(a[0]);assert a[2]==0 and a[5]==0x80
            if p==self.dbpath:assert a[1]==0x80000000 and a[4]==3 and self.lock and not self.dbopen
            elif p==self.dbpath+'.restore.partial':assert self.lock and a[4]==3
            else:assert (p.endswith('\\MediaLibrary.before.edb') or p.endswith('\\MediaLibrary.before.edb.partial')) and p.startswith('\\Hard Disk2\\MtpExport-')
            self.calls.append((n,p,a[1],a[4]))
            if self.fail_source_open and p==self.dbpath:r=0xffffffff;self.error=32
            elif self.reopen_fail and p!=self.dbpath and a[4]==3:r=0xffffffff;self.error=5
            elif (a[4]==3 and p not in self.fs) or (a[4]==1 and p in self.fs):r=0xffffffff;self.error=2
            else:
                if a[4]==1:self.fs[p]=0;self.content[p]=b''
                self.next_handle+=1;r=self.next_handle;self.handles[r]=[p,0,a[1]]
        elif n=='GetFileSize':
            self.put(a[1],self.fs[self.handles[a[0]][0]]>>32);r=self.fs[self.handles[a[0]][0]]&0xffffffff
        elif n in ['ReadFile','WriteFile']:
            p,pos,access=self.handles[a[0]];assert self.lock
            self.calls.append((n,p,a[2]))
            if self.io_failure==n:r=0;self.error=5
            elif n=='ReadFile':
                raw=self.content[p][pos:pos+a[2]]
                if self.short_read and raw:raw=raw[:-1]
                if self.corrupt and p!=self.dbpath and raw:raw=bytes([raw[0]^1])+raw[1:]
                if self.extra_eof and not raw:raw=b'x'
                uc.mem_write(a[1],raw);self.put(a[3],len(raw));self.handles[a[0]][1]+=len(raw)
            else:
                assert access==0x40000000 and p!=self.dbpath
                raw=bytes(uc.mem_read(a[1],a[2]));raw=raw[:-1] if self.short_write and raw else raw
                self.content[p]+=raw;self.fs[p]+=len(raw);self.put(a[3],len(raw));self.handles[a[0]][1]+=len(raw)
                if self.cancel_backup:self.stop=True
        elif n=='FlushFileBuffers':
            self.calls.append((n,));r=0 if self.io_failure==n or (self.restore_flush_fail and self.handles[a[0]][0].endswith('.restore.partial')) else 1;self.error=5 if not r else self.error
        elif n=='SetFilePointer':assert a[1:4]==[0,0,0];self.handles[a[0]][1]=0;r=0xffffffff if self.rewind_fail else 0
        elif n=='CloseHandle':
            self.calls.append((n,a[0]));f=self.handles.pop(a[0],None)
            if f and (self.close_failure or (self.restore_close_fail and f[0].endswith('.restore.partial'))):r=0;self.error=5
        elif n=='GetFileAttributesW':
            p=self.string(a[0]);self.calls.append((n,p))
            if p.endswith('\\__edb_probe__.edb'):
                r=0x80 if self.probe_exists else 0xffffffff;self.error=self.probe_attr_error if self.probe_attr_error is not None else 2 if r==0xffffffff else 0
            else:r=0x80 if p in self.fs else 0xffffffff;self.error=2 if r==0xffffffff else 0
        elif n=='DBInitialize':
            assert a[0]==B and self.lock and not self.handles and self.get('backupVerified')==1
            assert self.content[self.string(self.address('backupPath'))]==self.content[self.dbpath]
            self.calls.append((n,));r=self.init_result;self.dbopen=r<0x80000000
            if self.init_deletes:del self.fs[self.dbpath]
            if self.init_changes:self.content[self.dbpath]=b'X'+self.content[self.dbpath][1:]
        elif n=='DBClose':assert a[0]==B and self.dbopen and self.lock;self.calls.append((n,));self.dbopen=False;r=self.db_close_result
        elif n=='MoveFileW':
            src,dst=self.string(a[0]),self.string(a[1]);assert not self.handles and self.lock
            if dst==self.dbpath:
                assert src==self.dbpath+'.restore.partial' and self.get('backupVerified')==1 and dst not in self.fs
            else:assert src==dst+'.partial' and dst.endswith('\\MediaLibrary.before.edb') and dst.startswith('\\Hard Disk2\\MtpExport-')
            self.calls.append((n,src,dst));r=0 if self.rename_fail or (self.restore_rename_fail and dst==self.dbpath) else 1
            if r:assert dst not in self.fs;self.fs[dst]=self.fs.pop(src);self.content[dst]=self.content.pop(src)
            else:self.error=5
        elif n=='CreateEventW':
            title=self.string(a[3]);self.calls.append((n,title));r=66 if title=='PMC/Started' else 11 if title else 22
        elif n=='EventModify':
            if a[0]==66:assert not self.dbopen and not self.lock and not self.handles
            self.calls.append((n,a[0],a[1]));self.stop=True;r=0 if self.signal_fail else 1;self.error=5 if self.signal_fail else self.error
        elif n=='GetTickCount':r=1000
        elif n=='GetModuleHandleW':r=77
        elif n=='CreateThread':self.calls.append((n,a[2]));r=33
        elif n=='GetMessageW':r=0
        elif n=='FindWindowW':r=0
        elif n=='GetSystemMetrics':r=240 if a[0]==0 else 320
        elif n=='CreateWindowExW':r=9
        elif n=='ExitThread':self.calls.append((n,a[0]));uc.emu_stop();return
        elif n in ['DeleteFileW','RemoveDirectoryW']:raise AssertionError('Original mutation '+n)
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
        m.fs['\\Hard Disk\\nk.bin']=0x20000000-32;m.copy_fail.add('\\Hard Disk\\nk.bin');m.write('mode',3);m.call('run')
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
        assert m.get('lastError')==183 and m.has('DBClose')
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
    def guard_success(m):
        m.call('run');assert m.get('backupVerified')==1 and m.get('bytesCopied')==44
        assert m.content[m.string(m.address('backupPath'))]==bytes(range(32))
        names=[c[0] for c in m.calls];assert names.index('FlushFileBuffers')<names.index('DBInitialize')<names.index('FindOrCreateItem')<names.index('DBClose')<names.index('ReleaseMutex')<names.index('EventModify')
        assert len(m.has('CeEnumDBVolumes'))==3 and not m.handles and not m.lock
    check('Exclusive verified DB backup precedes init; DB closes and mutex releases before USB',guard_success)
    def multi_chunk(m):
        original=bytes(i%251 for i in range(9001));m.fs[m.dbpath]=len(original);m.content[m.dbpath]=original;m.call('run')
        assert m.content[m.string(m.address('backupPath'))]==original and m.get('bytesCopied')==9013 and m.get('completed')==1
        assert len(m.has('WriteFile'))==3
    check('Multi-chunk backup verifies exact bytes including final short chunk',multi_chunk)
    for key in ['MediaLibrary','MediaRoot']:
        def missing_reg(m,key=key):
            del m.registry[key];m.call('run');assert not m.has('DBInitialize') and not m.has('CreateFileW') and not m.has('EventModify') and m.get('failed')==1
        check('Missing registry value fails closed: '+key,missing_reg)
    for key,value in [('MediaLibrary','{unknown}'),('MediaRoot','\\Windows')]:
        def unknown_reg(m,key=key,value=value):
            m.registry[key]=value;m.call('run');assert not m.has('DBInitialize') and not m.has('CreateFileW') and m.get('failureError')==50
        check('Unknown DB contract rejected: '+key,unknown_reg)
    def bad_reg(m):
        m.regtype=3;m.call('run');assert m.get('failureError')==13 and not m.has('DBInitialize')
    check('Non REG_SZ rejected before DB access',bad_reg)
    def no_db(m):
        del m.fs[m.dbpath];m.call('run');assert m.get('backupVerified')==0 and not m.has('DBInitialize') and not m.has('EventModify')
    check('Missing original DB is not initialized or fabricated',no_db)
    def mounted(m):
        m.mounted=True;m.call('run');assert m.get('failureError')==32 and not m.has('CreateFileW') and not m.has('DBInitialize')
    check('Mounted DB fails closed before exclusive source open',mounted)
    def enum_error(m):
        m.enum_error=5;m.call('run');assert m.get('failureError')==5 and not m.has('DBInitialize')
    check('Volume enumeration error is not treated as unmounted',enum_error)
    def enum_limit(m):
        m.enum_forever=True;m.call('run');assert m.get('failureError')==31 and not m.has('DBInitialize')
    check('Nonterminating volume list fails at bounded limit',enum_limit)
    for status in [258,128]:
        def mutex_status(m,status=status):
            m.mutex_wait=status;m.call('run');assert not m.has('CreateFileW') and not m.has('DBInitialize') and not m.has('EventModify')
            assert not m.lock
        check('Busy/abandoned mutex cannot authorize DB init: '+str(status),mutex_status)
    for api in ['ReadFile','WriteFile','FlushFileBuffers']:
        def io_fail(m,api=api):
            m.io_failure=api;m.call('run');assert m.get('backupVerified')==0 and not m.has('DBInitialize') and not m.handles and not m.has('EventModify')
        check('Backup IO error prevents native init: '+api,io_fail)
    for flag in ['corrupt','extra_eof','close_failure','cancel_backup','short_read','short_write','reopen_fail','rewind_fail','fail_source_open','rename_fail']:
        def verify_fail(m,flag=flag):
            setattr(m,flag,True);m.call('run');assert not m.has('DBInitialize') and m.get('backupVerified')==0 and not m.has('EventModify') and not m.handles
        check('Backup verification/cancel prevents native init: '+flag,verify_fail)
    def restore(m):
        m.init_result=0x80004005;m.init_deletes=True;m.call('run');assert len(m.has('RecoveryCopy'))==1 and m.get('recoveryState')==4
        assert m.content[m.dbpath]==bytes(range(32)) and not m.has('EventModify') and not m.has('DBClose')
    check('Failed native init restores only missing original from verified copy',restore)
    def preserve(m):
        m.init_result=0x80004005;m.call('run');assert not m.has('RecoveryCopy') and m.get('recoveryState')==2 and m.content[m.dbpath]==bytes(range(32))
    check('Failed init never overwrites surviving original DB',preserve)
    def restore_fail(m):
        m.init_result=0x80004005;m.init_deletes=True;m.restore_fail=True;m.call('run');assert m.get('recoveryState')==3 and m.get('recoveryError')==5 and not m.has('EventModify')
    check('Recovery failure explicitly reported without USB signal',restore_fail)
    def init_one(m):
        m.init_result=1;m.call('run');assert m.has('DBClose') and not m.has('FindOrCreateItem') and not m.has('EventModify') and not m.has('RecoveryCopy')
    check('Nonzero successful init is closed and stopped, never assumed ready',init_one)
    def dbclose_fail(m):
        m.db_close_result=0x80004005;m.call('run');assert len(m.has('DBClose'))==1 and not m.has('EventModify') and m.get('failed')==1
    check('Native uninitialize failure prevents USB activation',dbclose_fail)
    def late_dbfail(m):
        m.property_fail=2;m.property_fail_name='a.txt';m.write('mode',3);m.call('run')
        assert m.get('copied')==1 and m.get('databaseFailed')==1 and not m.has('EventModify')
        assert not any(c[1]=='\\Hard Disk2\\normal.bin' for c in m.has('CopyFileW')) and m.has('DBClose')
    check('DB update error after a successful file stops traversal and USB signal',late_dbfail)
    def changed_original(m):
        m.init_result=0x80004005;m.init_changes=True;m.call('run');assert m.get('recoveryState')==5 and not m.has('RecoveryCopy')
        assert m.content[m.dbpath][0]==ord('X') and not m.has('EventModify')
    check('Failed init changed surviving DB is reported, never overwritten',changed_original)
    for flag in ['recovery_corrupt','restore_flush_fail','restore_close_fail','restore_rename_fail']:
        def partial_recovery(m,flag=flag):
            m.init_result=0x80004005;m.init_deletes=True;setattr(m,flag,True);m.call('run')
            assert m.get('recoveryState')==3 and m.dbpath not in m.fs and not m.has('EventModify') and not m.handles
        check('Recovery partial cannot replace original on failure: '+flag,partial_recovery)
    for path in ['relative.edb','/Other.edb','\\Hard Disk2\\..\\Other.edb','\\Hard Disk2\\\\Other.edb']:
        def bad_mount(m,path=path):
            m.mount_path=path;m.call('run');assert not m.has('DBInitialize') and not m.has('CreateFileW') and m.get('failureError')==13
        check('Malformed mounted volume path fails closed: '+path,bad_mount)
    for round_number in [2,3]:
        def mounted_later(m,round_number=round_number):
            m.mounted_after=round_number;m.call('run');assert not m.has('DBInitialize') and not m.has('EventModify') and m.get('failureError')==32
        check('DB mounted during backup/preinit check prevents init: '+str(round_number),mounted_later)
    def lazy_success(m):
        m.engine_loaded=False;m.call('run');assert m.get('completed')==1 and m.get('backupVerified')==1 and len(m.has('CeMountDBVolEx'))==1
        assert not m.has('CeUnmountDBVol') and len(m.has('CeEnumDBVolumes'))==4
        names=[c[0] for c in m.calls];assert names.index('CeMountDBVolEx')<names.index('CreateFileW')<names.index('DBInitialize')
    check('Lazy EDB initializes with missing OPEN_EXISTING probe, then re-enumerates and backs up before DB init',lazy_success)
    def already_loaded(m):
        m.call('run');assert not m.has('CeMountDBVolEx') and not any(c[1] in OPTIONAL for c in m.has('GetProcAddressW'))
    check('Loaded EDB never resolves or invokes optional loader APIs',already_loaded)
    for api in OPTIONAL:
        def missing_optional(m,api=api):
            m.engine_loaded=False;m.missing.add(api);m.call('run');assert m.get('failureError')==127 and not m.has('CeMountDBVolEx') and not m.has('DBInitialize') and not m.has('CreateFileW')
        check('Missing lazy EDB optional API fails closed: '+api,missing_optional)
    for error in [50,126,5,0]:
        def mount_failed(m,error=error):
            m.engine_loaded=False;m.mount_error=error;m.call('run');assert m.get('failureError')==(error or 31)
            assert len(m.has('CeMountDBVolEx'))==1 and not m.has('CreateFileW') and not m.has('DBInitialize') and not m.has('EventModify')
        check('Unexpected probe open error does not authorize unmounted DB: '+str(error),mount_failed)
    def mount_stale(m):
        m.engine_loaded=False;m.mount_stale=True;m.call('run');assert m.get('failureError')==31 and not m.has('DBInitialize')
    check('Probe false result cannot reuse stale FILE_NOT_FOUND from attribute check',mount_stale)
    def probe_exists(m):
        m.engine_loaded=False;m.probe_exists=True;m.call('run');assert m.get('failureError')==183 and not m.has('CeMountDBVolEx') and not m.has('DBInitialize')
    check('Unexpected existing probe is never mounted',probe_exists)
    for error in [5,0]:
        def attr_error(m,error=error):
            m.engine_loaded=False;m.probe_attr_error=error;m.call('run');assert m.get('failureError')==(error or 31) and not m.has('CeMountDBVolEx') and not m.has('DBInitialize')
        check('Probe attributes must prove missing file: '+str(error),attr_error)
    for failed in [False,True]:
        def unexpected_success(m,failed=failed):
            m.engine_loaded=False;m.mount_success=True;m.unmount_fail=failed;m.call('run')
            assert len(m.has('CeUnmountDBVol'))==1 and m.get('failureError')==(5 if failed else 183) and not m.has('DBInitialize') and not m.has('CreateFileW')
        check('Unexpected successful probe mount unmounts only returned GUID then stops: '+str(failed),unexpected_success)
    def repeat50(m):
        m.engine_loaded=False;m.repeat_enum50=True;m.call('run');assert m.get('failureError')==50 and len(m.has('CeMountDBVolEx'))==1 and len(m.has('CeEnumDBVolumes'))==2 and not m.has('DBInitialize')
    check('Repeated enumeration error50 is bounded to one bootstrap attempt',repeat50)
    def midlist(m):
        m.midlist50=True;m.call('run');assert m.get('failureError')==50 and not m.has('CeMountDBVolEx') and not m.has('CreateFileW') and not m.has('DBInitialize')
    check('Error50 after first enumerated volume never bootstraps or assumes unmounted',midlist)
    def mounted_loaded(m):
        m.engine_loaded=False;m.afterload_mounted=True;m.call('run');assert m.get('failureError')==32 and len(m.has('CeMountDBVolEx'))==1 and not m.has('CreateFileW') and not m.has('DBInitialize')
    check('Target DB detected mounted after lazy engine loads prevents backup and init',mounted_loaded)
    def unmount_without_error(m):
        m.engine_loaded=False;m.mount_success=True;m.unmount_fail=True;m.unmount_error=0;m.call('run')
        assert m.get('failureError')==31 and not m.has('DBInitialize')
    check('Probe unmount failure without Win32 error maps to31 not successful-looking zero',unmount_without_error)
    for guid in [(255,0,0,0),(0,0,0,0),(0xffffffff,)*4,(0x12345,0,0,0)]:
        def invalid_guid(m,guid=guid):
            m.engine_loaded=False;m.mount_success=True;m.probe_guid=guid;m.call('run')
            assert m.get('failureError')==13 and not m.has('CeUnmountDBVol') and not m.has('DBInitialize')
        check('Invalid probe output GUID is never passed to unmount: '+str(guid),invalid_guid)

    return out

if __name__=='__main__':
    results=[{'base':hex(base),'cases':tests(base)} for base in [0x10000,0x210000]]
    report={'passed':sum(len(r['cases']) for r in results),'runs':results,'limitations':'Native ROM API, actual thread scheduling, USB/MTP/WPD and MET802 ABI compatibility unverified. No device access.'}
    (HERE/'generated/test-report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report,indent=2))
