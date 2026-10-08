"""Execute the built ARM PE with CE API stubs; no physical device is accessed."""
from pathlib import Path
import json, struct
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC
from build import ELF, BASE

HERE = Path(__file__).resolve().parent
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
STOP, STUB, STACK = 0x700000, 0x710000, 0x800000
HOME = '\\Hard Disk2\\firmware'

class Machine:
    def __init__(self, base):
        self.base = base
        elf = ELF(HERE/'generated/filer.elf')
        self.syms = elf.symbols()
        pe = pefile.PE(str(HERE/'generated/KeyFiler.exe'))
        pe.relocate_image(base)
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        size = (pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095
        self.uc.mem_map(base, size)
        self.uc.mem_write(base, pe.get_memory_mapped_image())
        self.uc.mem_map(STOP, 0x20000)
        self.uc.mem_map(STACK, 0x20000)
        self.api = {}
        ordinal_names = json.loads((HERE/'generated/build-report.json').read_text())['imports']
        ordinal_names = {v:k for k,v in ordinal_names.items()}
        for i, imp in enumerate(pe.DIRECTORY_ENTRY_IMPORT[0].imports):
            addr = STUB+i*4
            self.api[addr] = ordinal_names[imp.ordinal]
            self.uc.mem_write(imp.address, struct.pack('<I', addr))
        self.error, self.calls, self.search = 0, [], []
        self.nodes = {HOME:16, HOME+'\\folder':16, HOME+'\\Alpha.exe':0,
                      HOME+'\\note.txt':0, HOME+'\\rom.exe':0x40,
                      '\\Hard Disk2':16, '\\':16}
        self.uc.hook_add(UC_HOOK_CODE, self.hook)

    def address(self, name): return self.syms[name][0]+self.base-BASE
    def integer(self, name):
        n = self.syms[name][1]
        return int.from_bytes(self.uc.mem_read(self.address(name), min(n,4)), 'little')
    def string(self, p):
        out = bytearray()
        for i in range(1024):
            ch = bytes(self.uc.mem_read(p+i*2,2))
            if ch == b'\0\0': return out.decode('utf-16le')
            out.extend(ch)
        raise AssertionError('Unterminated CE string')
    def getstr(self, name): return self.string(self.address(name))
    def putstr(self, name, value):
        self.uc.mem_write(self.address(name), value.encode('utf-16le')+b'\0\0')
    def arg(self, n):
        return self.uc.reg_read(REGS[n]) if n<4 else struct.unpack('<I',self.uc.mem_read(self.uc.reg_read(UC_ARM_REG_SP)+(n-4)*4,4))[0]
    def fill_find(self, p, full):
        b = bytearray(560)
        struct.pack_into('<I', b, 0, self.nodes[full])
        struct.pack_into('<I', b, 32, 123)
        name = full.rsplit('\\',1)[-1].encode('utf-16le')
        b[40:40+len(name)] = name
        self.uc.mem_write(p,bytes(b))
    def hook(self, uc, addr, size, data):
        if addr == STOP:
            uc.emu_stop(); return
        if addr not in self.api: return
        name = self.api[addr]
        ret = 1
        if name == 'GetLastError': ret = self.error
        elif name == 'FindFirstFileW':
            prefix = self.string(self.arg(0))[:-1]
            self.search = [p for p in self.nodes if p.startswith(prefix) and '\\' not in p[len(prefix):] and p!=prefix.rstrip('\\')]
            if self.search: self.fill_find(self.arg(1), self.search.pop(0)); ret=44
            else: self.error=2; ret=0xffffffff
        elif name == 'FindNextFileW':
            if self.search: self.fill_find(self.arg(1), self.search.pop(0))
            else: self.error=18; ret=0
        elif name == 'GetFileAttributesW':
            p = self.string(self.arg(0)); ret=self.nodes.get(p,0xffffffff)
            if ret==0xffffffff: self.error=2
        elif name == 'CopyFileW':
            source,target,refuse = self.string(self.arg(0)),self.string(self.arg(1)),self.arg(2)
            self.calls.append((name,source,target,refuse))
            if target in self.nodes and refuse: self.error=80;ret=0
            else: self.nodes[target]=self.nodes[source]
        elif name == 'MoveFileW':
            source,target = self.string(self.arg(0)),self.string(self.arg(1))
            self.calls.append((name,source,target))
            if target in self.nodes: self.error=183;ret=0
            else: self.nodes[target]=self.nodes.pop(source)
        elif name in ('DeleteFileW','RemoveDirectoryW'):
            p = self.string(self.arg(0));self.calls.append((name,p));self.nodes.pop(p)
        elif name == 'CreateProcessW':
            p = self.string(self.arg(0));self.calls.append((name,p,self.arg(1)))
            self.uc.mem_write(self.arg(9),struct.pack('<4I',100,101,1,2))
        elif name == 'CloseHandle': self.calls.append((name,self.arg(0)))
        elif name == 'GetSystemMetrics': ret=240 if self.arg(0)==0 else 320
        elif name == 'CreateWindowExW':
            self.calls.append((name,self.arg(6),self.arg(7)));ret=9
        elif name == 'GetMessageW': ret=0
        elif name == 'ExitThread':
            self.calls.append((name,self.arg(0)));uc.emu_stop();return
        elif name == 'DestroyWindow': self.calls.append((name,self.arg(0)))
        uc.reg_write(UC_ARM_REG_R0,ret&0xffffffff)
        uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
    def call(self, function, *args):
        self.uc.reg_write(UC_ARM_REG_SP,STACK+0x1f000)
        self.uc.reg_write(UC_ARM_REG_LR,STOP)
        for i,r in enumerate(REGS):self.uc.reg_write(r,args[i] if i<len(args) else 0)
        self.uc.emu_start(self.address(function),STOP+4,count=3000000)
        assert self.uc.reg_read(UC_ARM_REG_PC) in (STOP,*self.api), 'Instruction budget exhausted'
    def key(self, vk, message=0x100):
        self.call('procedure',9,message,0 if message==0x312 else vk,vk<<16 if message==0x312 else 0)
    def select(self, name):
        for i in range(self.integer('count')):
            if self.string(self.address('items')+i*532)==name:
                self.uc.mem_write(self.address('selected'),struct.pack('<I',i));return
        raise AssertionError('Missing fixture '+name)
    def action(self, index):
        self.key(0x24)
        for _ in range(index):self.key(0x28)
        self.key(13)

def tests(base):
    results=[]
    def check(name, fn):
        m=Machine(base);m.call('refresh');fn(m);results.append(name)
    def listing(m):
        assert m.integer('count')==4
        assert m.string(m.address('items'))=='folder'
        assert m.string(m.address('items')+532)=='Alpha.exe'
    check('Directory-first case-insensitive listing',listing)
    def arrows(m):
        m.key(38);assert m.integer('selected')==0 and m.integer('menu')==1
        m.key(8);assert m.integer('menu')==0
        m.key(40);assert m.integer('selected')==1
        m.key(39);assert m.integer('selected')==3
        m.key(37);assert m.integer('selected')==0
    check('Directional selection and page boundaries',arrows)
    def navigation(m):
        m.key(13);assert m.getstr('path')==HOME+'\\folder'
        m.key(8);assert m.getstr('path')==HOME
    check('OK enters folder; Back returns to parent',navigation)
    def menu(m):
        m.key(0x24,0x312);assert m.integer('menu')==1
        m.key(8);assert m.integer('menu')==0
        m.key(0x5b,0x104);assert m.integer('menu')==1
    check('Home hotkey and Windows system key open menu',menu)
    def playback(m):
        m.nodes[HOME+'\\new.txt']=0;m.key(0xb3)
        assert m.integer('count')==5 and '0x000000B3' in m.getstr('keyStatus')
    check('Media Play/Pause refresh and VK diagnostics',playback)
    def exe(m):
        m.select('Alpha.exe');m.key(13)
        assert ('CreateProcessW',HOME+'\\Alpha.exe',0) in m.calls
        assert ('CloseHandle',100) in m.calls and ('CloseHandle',101) in m.calls
    check('EXE launch and child handle cleanup',exe)
    def nonexe(m):
        m.select('note.txt');m.key(13)
        assert not any(c[0]=='CreateProcessW' for c in m.calls)
    check('Non-EXE launch refusal',nonexe)
    def copy(m):
        m.select('note.txt');m.action(4);m.action(5)
        assert ('CopyFileW',HOME+'\\note.txt',HOME+'\\note.txt',1) in m.calls
        assert 'error 80' in m.getstr('status')
        m.select('folder');m.key(13);m.action(5)
        assert HOME+'\\folder\\note.txt' in m.nodes
    check('Copy explicitly refuses overwrite and pastes in destination',copy)
    def rename(m):
        m.select('note.txt');m.action(6);assert m.integer('editing')==1
        m.key(8);m.key(13);assert m.getstr('editName')=='note.txa'
        m.putstr('editName','Alpha.exe');m.key(0xb3)
        assert not any(c[0]=='MoveFileW' for c in m.calls)
        m.putstr('editName','renamed.txt');m.key(0xb3)
        assert ('MoveFileW',HOME+'\\note.txt',HOME+'\\renamed.txt') in m.calls
    check('Key-only rename editing, collision refusal and successful move',rename)
    def deletion(m):
        m.select('note.txt');m.action(7);assert m.integer('deleteConfirm')==1
        m.key(13);assert HOME+'\\note.txt' in m.nodes
        m.action(7);m.key(39);m.key(13)
        assert ('DeleteFileW',HOME+'\\note.txt') in m.calls
    check('Deletion defaults to No and requires Yes plus OK',deletion)
    def rom(m):
        m.select('rom.exe');m.action(6);assert m.integer('editing')==0
        m.action(7);assert m.integer('deleteConfirm')==0
        assert not any(c[0] in ('DeleteFileW','MoveFileW') for c in m.calls)
        m.nodes[HOME+'\\note.txt']=1;m.select('note.txt');m.action(7)
        assert m.integer('deleteConfirm')==0
    check('ROM and read-only mutation refusal',rom)
    def startup(m):
        m.call('entry');assert ('CreateWindowExW',240,320) in m.calls
        assert ('ExitThread',0) in m.calls
    check('Startup uses device screen dimensions and clean message-loop exit',startup)
    return results

if __name__=='__main__':
    report={'scope':'Actual ARM PE execution with simulated CE APIs; not real-device validation','runs':[]}
    for base in (0x10000,0x210000):
        cases=tests(base);report['runs'].append({'image_base':hex(base),'passed':len(cases),'cases':cases})
    (HERE/'generated/emulation-report.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(report,indent=2))
