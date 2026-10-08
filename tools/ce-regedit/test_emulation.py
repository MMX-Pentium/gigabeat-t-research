"""Execute the built ARM PE with CE API stubs; no physical device is accessed."""
from pathlib import Path
import hashlib, json, struct
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC
from build import ELF, BASE

HERE = Path(__file__).resolve().parent
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
STOP, STUB, STACK, SCRATCH = 0x700000, 0x710000, 0x800000, 0x900000

HKCR, HKCU, HKLM, HKU = 'HKEY_CLASSES_ROOT', 'HKEY_CURRENT_USER', 'HKEY_LOCAL_MACHINE', 'HKEY_USERS'
ROOTS = {0x80000000: HKCR, 0x80000001: HKCU, 0x80000002: HKLM, 0x80000003: HKU}

REG_SZ, REG_EXPAND_SZ, REG_BINARY, REG_DWORD, REG_MULTI_SZ = 1, 2, 3, 4, 7
ERROR_SUCCESS, ERROR_FILE_NOT_FOUND, ERROR_MORE_DATA, ERROR_NO_MORE_ITEMS, ERROR_ALREADY_EXISTS = 0, 2, 234, 259, 183

GENERIC_READ, GENERIC_WRITE = 0x80000000, 0x40000000
CREATE_ALWAYS, OPEN_EXISTING = 2, 3

HOME = '\\Hard Disk2\\firmware'
BOOT = HOME+'\\CEScript'
TEMP = HOME+'\\RegEdit.CEScript.tmp'
SCRIPT = b'AC_OFFLINE_FRUP_START\r\napp:\\Hard Disk2\\firmware\\RegEdit.exe\r\n'

ITEM_SIZE = 572
K_SUBKEY, K_VALUE = 0, 1
M_VIEW, M_MENU, M_EDIT, M_CONFIRM, M_CHOOSE, M_PICK, M_INFO = 0, 1, 2, 3, 4, 5, 6
VK_BACK, VK_RETURN, VK_ESCAPE, VK_LEFT, VK_UP, VK_RIGHT, VK_DOWN, VK_HOME, VK_LWIN, VK_PLAY = 8, 13, 27, 37, 38, 39, 40, 0x24, 0x5b, 0xfa


def w16(text):
    return text.encode('utf-16le')+b'\0\0'


class Machine:
    def __init__(self, base):
        self.base = base
        elf = ELF(HERE/'generated/regedit.elf')
        self.syms = elf.symbols()
        pe = pefile.PE(str(HERE/'generated/RegEdit.exe'))
        pe.relocate_image(base)
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        size = (pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095
        self.uc.mem_map(base, size)
        self.uc.mem_write(base, pe.get_memory_mapped_image())
        self.uc.mem_map(STOP, 0x10000)
        self.uc.mem_map(STUB, 0x10000)
        self.uc.mem_map(STACK, 0x20000)
        self.uc.mem_map(SCRATCH, 0x10000)
        self.api = {}
        ordinal_names = json.loads((HERE/'generated/build-report.json').read_text())['imports']
        ordinal_names = {v: k for k, v in ordinal_names.items()}
        for i, imp in enumerate(pe.DIRECTORY_ENTRY_IMPORT[0].imports):
            addr = STUB+i*4
            self.api[addr] = ordinal_names[imp.ordinal]
            self.uc.mem_write(imp.address, struct.pack('<I', addr))
        self.error, self.calls, self.faults, self.search = 0, [], {}, []
        self.screen = []
        self.handles, self.next_handle, self.offsets = {}, 0x400, {}
        self.reg, self.files, self.dirs = {}, {}, set(['\\', '\\Hard Disk2', HOME, '\\Hard Disk2\\Music'])
        self.reset_registry()
        self.uc.hook_add(UC_HOOK_CODE, self.hook)

    def reset_registry(self):
        self.reg = {}
        for path in (HKCR, HKCU, HKLM, HKU):
            self.key(path)
        self.key(HKCU+'\\ControlPanel')
        self.key(HKLM+'\\Software')
        self.key(HKLM+'\\Software\\Test', {
            'Str': (REG_SZ, w16('hello')),
            'Expand': (REG_EXPAND_SZ, w16('%PATH%')),
            'Num': (REG_DWORD, b'\x01\x00\x00\x00'),
            'Blob': (REG_BINARY, b'\x01\x02\x03'),
            'Multi': (REG_MULTI_SZ, w16('a')+w16('b')),
        })
        self.key(HKLM+'\\Init', {'Launch10': (REG_SZ, w16('pmcstart.exe'))})

    def key(self, path, values=None):
        if path not in self.reg:
            self.reg[path] = {'sub': set(), 'val': dict(values or {})}
        elif values:
            self.reg[path]['val'].update(values)
        head, _, tail = path.rpartition('\\')
        if head and head in self.reg:
            self.reg[head]['sub'].add(tail)
        return self.reg[path]

    # ---- helpers -------------------------------------------------------
    def address(self, name):
        return self.syms[name][0]+self.base-BASE

    def integer(self, name):
        n = self.syms[name][1]
        return int.from_bytes(self.uc.mem_read(self.address(name), min(n, 4)), 'little')

    def signed(self, name):
        value = self.integer(name)
        return value-0x100000000 if value & 0x80000000 else value

    def string(self, p):
        out = bytearray()
        for i in range(4096):
            ch = bytes(self.uc.mem_read(p+i*2, 2))
            if ch == b'\0\0':
                return out.decode('utf-16le')
            out.extend(ch)
        raise AssertionError('Unterminated CE string')

    def getstr(self, name):
        return self.string(self.address(name))

    def putstr(self, name, value):
        self.uc.mem_write(self.address(name), w16(value))

    def item(self, index):
        return self.address('items')+index*ITEM_SIZE

    def item_name(self, index):
        return self.string(self.item(index))

    def item_field(self, index, field):
        off = {'kind': 520, 'type': 524, 'size': 528}[field]
        return struct.unpack('<I', self.uc.mem_read(self.item(index)+off, 4))[0]

    def read32(self, p):
        return struct.unpack('<I', self.uc.mem_read(p, 4))[0]

    def arg(self, n):
        if n < 4:
            return self.uc.reg_read(REGS[n])
        return self.read32(self.uc.reg_read(UC_ARM_REG_SP)+(n-4)*4)

    def u32(self, address):
        return struct.unpack('<I', self.uc.mem_read(address, 4))[0]

    def ret(self, uc, value):
        uc.reg_write(UC_ARM_REG_R0, value & 0xffffffff)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def write_wstr(self, p, text):
        blob = text.encode('utf-16le')
        self.uc.mem_write(p, blob+b'\0\0' if text else b'\0\0')
        return len(text)

    def read_wstr(self, p):
        if not p:
            return None
        return self.string(p)

    def join(self, base, sub):
        if sub is None:
            return base
        sub = sub.lstrip('\\')
        return base+('\\'+sub if sub else '')

    def base_path(self, handle):
        return ROOTS[handle] if handle in ROOTS else self.handles.get(handle)

    def children(self, parent):
        result = set()
        entries = [(path, False) for path in self.files]+[(path, True) for path in self.dirs]
        for path, isdir in entries:
            head, _, tail = path.rpartition('\\')
            head = head or '\\'
            if head == parent and tail:
                result.add((tail, isdir, len(self.files.get(path, b''))))
        return sorted(result)

    # ---- API stubs -----------------------------------------------------
    def hook(self, uc, addr, size, data):
        if addr == STOP:
            uc.emu_stop()
            return
        if addr not in self.api:
            return
        name = self.api[addr]
        ret = 1
        if name == 'GetLastError':
            ret = self.error
        elif name == 'RegOpenKeyExW':
            root, sub, _opts, _sam, out = self.arg(0), self.read_wstr(self.arg(1)), self.arg(2), self.arg(3), self.arg(4)
            path = self.join(self.base_path(root), sub)
            if path in self.reg:
                self.next_handle += 1
                self.handles[self.next_handle] = path
                uc.mem_write(out, struct.pack('<I', self.next_handle))
                ret = 0
            else:
                self.error = 2
                ret = 2
        elif name == 'RegCreateKeyExW':
            sub, out, disp = self.read_wstr(self.arg(1)), self.arg(7), self.arg(8)
            path = self.join(self.base_path(self.arg(0)), sub)
            fresh = path not in self.reg
            parts = path.split('\\')
            for i in range(1, len(parts)+1):
                self.key('\\'.join(parts[:i]))
            self.next_handle += 1
            self.handles[self.next_handle] = path
            uc.mem_write(out, struct.pack('<I', self.next_handle))
            if disp:
                uc.mem_write(disp, struct.pack('<I', 1 if fresh else 2))
            ret = 0
        elif name == 'RegCloseKey':
            self.handles.pop(self.arg(0), None)
            ret = 0
        elif name == 'RegEnumKeyExW':
            h, index, pname, plen = self.arg(0), self.arg(1), self.arg(2), self.arg(3)
            subs = sorted(self.reg[self.handles[h]]['sub'])
            if index >= len(subs):
                ret = ERROR_NO_MORE_ITEMS
            else:
                text = subs[index]
                cap = self.read32(plen)
                if len(text)+1 > cap:
                    ret = ERROR_MORE_DATA
                else:
                    self.write_wstr(pname, text)
                    uc.mem_write(plen, struct.pack('<I', len(text)))
                    ret = 0
        elif name == 'RegEnumValueW':
            h, index, pname, plen = self.arg(0), self.arg(1), self.arg(2), self.arg(3)
            ptype, pdata, psize = self.arg(5), self.arg(6), self.arg(7)
            values = list(self.reg[self.handles[h]]['val'].items())
            if index >= len(values):
                ret = ERROR_NO_MORE_ITEMS
            else:
                vname, (vtype, vdata) = values[index]
                self.write_wstr(pname, vname)
                uc.mem_write(plen, struct.pack('<I', len(vname)))
                uc.mem_write(ptype, struct.pack('<I', vtype))
                cap = self.read32(psize)
                if pdata and cap:
                    uc.mem_write(pdata, vdata[:cap])
                uc.mem_write(psize, struct.pack('<I', len(vdata)))
                ret = ERROR_MORE_DATA if len(vdata) > cap else 0
        elif name == 'RegQueryValueExW':
            h, vname, ptype, pdata, psize = self.arg(0), self.read_wstr(self.arg(1)), self.arg(3), self.arg(4), self.arg(5)
            key = self.reg[self.handles[h]]
            vname = vname or ''
            if vname not in key['val']:
                self.error = 2
                ret = ERROR_FILE_NOT_FOUND
            else:
                vtype, vdata = key['val'][vname]
                cap = self.read32(psize)
                uc.mem_write(ptype, struct.pack('<I', vtype))
                if pdata and cap:
                    uc.mem_write(pdata, vdata[:cap])
                uc.mem_write(psize, struct.pack('<I', len(vdata)))
                ret = ERROR_MORE_DATA if len(vdata) > cap else 0
        elif name == 'RegSetValueExW':
            h, vname, _res, vtype, data, size = (self.arg(i) for i in range(6))
            vname = self.read_wstr(vname) or ''
            self.calls.append(('RegSetValueExW', self.handles[h], vname, vtype, bytes(self.uc.mem_read(data, size))))
            if self.faults.get('set'):
                self.error = self.faults['set']
                ret = self.faults['set']
            else:
                self.reg[self.handles[h]]['val'][vname] = (vtype, bytes(self.uc.mem_read(data, size)))
                ret = 0
        elif name == 'RegDeleteValueW':
            h, vname = self.arg(0), self.read_wstr(self.arg(1)) or ''
            self.calls.append(('RegDeleteValueW', self.handles[h], vname))
            self.reg[self.handles[h]]['val'].pop(vname, None)
            ret = 0
        elif name == 'RegDeleteKeyW':
            h, sub = self.arg(0), self.read_wstr(self.arg(1))
            path = self.join(self.handles[h], sub)
            self.calls.append(('RegDeleteKeyW', path))
            for existing in [p for p in self.reg if p == path or p.startswith(path+'\\')]:
                del self.reg[existing]
            head, _, tail = path.rpartition('\\')
            if head in self.reg:
                self.reg[head]['sub'].discard(tail)
            ret = 0
        elif name == 'RegFlushKey':
            self.calls.append(('RegFlushKey', self.handles[self.arg(0)]))
            ret = self.faults.get('flush', 0)
        elif name == 'CreateFileW':
            path, access, creation = self.read_wstr(self.arg(0)), self.arg(1), self.arg(4)
            self.calls.append(('CreateFileW', path, access, creation))
            if access == GENERIC_READ:
                if path not in self.files:
                    self.error = 2
                    ret = 0xffffffff
                else:
                    self.next_handle += 1
                    self.handles[self.next_handle] = ('file', path)
                    self.offsets[self.next_handle] = 0
                    ret = self.next_handle
            else:
                self.next_handle += 1
                self.handles[self.next_handle] = ('file', path)
                self.offsets[self.next_handle] = 0
                if creation == CREATE_ALWAYS:
                    self.files[path] = b''
                ret = self.next_handle
        elif name == 'ReadFile':
            h, buf, want, got = self.arg(0), self.arg(1), self.arg(2), self.arg(3)
            blob = self.files[self.handles[h][1]]
            start = self.offsets[h]
            chunk = blob[start:start+want]
            self.offsets[h] = start+len(chunk)
            if chunk:
                uc.mem_write(buf, chunk)
            uc.mem_write(got, struct.pack('<I', len(chunk)))
        elif name == 'WriteFile':
            h, buf, want, written = self.arg(0), self.arg(1), self.arg(2), self.arg(3)
            amount = min(want, self.faults.get('partial', want))
            if self.faults.get('write') == 'fail':
                self.error = self.faults.get('write_error', 29)
                ret = 0
                amount = 0
            elif self.faults.get('write') == 'zero':
                amount = 0
            self.files[self.handles[h][1]] += bytes(uc.mem_read(buf, amount))
            uc.mem_write(written, struct.pack('<I', amount))
        elif name == 'FlushFileBuffers':
            if self.faults.get('flush_file'):
                self.error = 29
                ret = 0
        elif name == 'CloseHandle':
            h = self.arg(0)
            self.calls.append(('CloseHandle', h))
            ret = 1 if self.handles.pop(h, None) is not None or self.faults.get('close_ok') else 0
        elif name == 'GetFileAttributesW':
            path = self.read_wstr(self.arg(0))
            if path in self.files:
                ret = 0
            elif path in self.dirs:
                ret = 16
            else:
                self.error = 2
                ret = 0xffffffff
        elif name == 'DeleteFileW':
            path = self.read_wstr(self.arg(0))
            self.calls.append(('DeleteFileW', path))
            ret = 1 if self.files.pop(path, None) is not None else 0
        elif name == 'MoveFileW':
            src, dst = self.read_wstr(self.arg(0)), self.read_wstr(self.arg(1))
            self.calls.append(('MoveFileW', src, dst))
            if self.faults.get('move') or dst in self.files:
                self.error = ERROR_ALREADY_EXISTS
                ret = 0
            else:
                self.files[dst] = self.files.pop(src, b'')
        elif name == 'FindFirstFileW':
            pattern = self.read_wstr(self.arg(0))
            parent = pattern[:-2] if pattern.endswith('\\*') else pattern
            self.search = self.children(parent)
            if self.search:
                self.fill_find(self.arg(1), self.search.pop(0))
                ret = 0x2a
            else:
                self.error = 2
                ret = 0xffffffff
        elif name == 'FindNextFileW':
            if self.search:
                self.fill_find(self.arg(1), self.search.pop(0))
            else:
                self.error = 18
                ret = 0
        elif name == 'FindClose':
            ret = 1
        elif name == 'CreateProcessW':
            self.calls.append(('CreateProcessW', self.read_wstr(self.arg(0))))
            uc.mem_write(self.arg(9), struct.pack('<4I', 100, 101, 1, 2))
            ret = 1
        elif name == 'GetSystemMetrics':
            ret = 240 if self.arg(0) == 0 else 320
        elif name == 'GetClientRect':
            uc.mem_write(self.arg(1), struct.pack('<4i', 0, 0, 240, 320))
            ret = 1
        elif name == 'DrawTextW':
            top = struct.unpack('<i', uc.mem_read(self.arg(3)+4, 4))[0]
            self.screen.append((top, self.string(self.arg(1))))
            ret = 1
        elif name in ('BeginPaint', 'EndPaint', 'SetBkMode', 'FillRect', 'InvalidateRect', 'UpdateWindow',
                      'ShowWindow', 'SetForegroundWindow', 'RegisterClassW', 'TranslateMessage', 'DeleteObject', 'DefWindowProcW'):
            ret = 1 if name != 'DefWindowProcW' else 0
        elif name in ('SetTextColor', 'SelectObject', 'GetStockObject', 'CreateSolidBrush', 'GetModuleHandleW'):
            ret = 0x400000
        elif name == 'CreateWindowExW':
            self.calls.append(('CreateWindowExW', self.arg(6), self.arg(7)))
            ret = 9
        elif name == 'GetMessageW':
            ret = 0
        elif name == 'DestroyWindow':
            self.calls.append(('DestroyWindow', self.arg(0)))
            ret = 1
        elif name == 'ExitThread':
            self.calls.append(('ExitThread', self.arg(0)))
            uc.emu_stop()
            return
        self.ret(uc, ret)

    def fill_find(self, p, entry):
        text, isdir, size = entry
        blob = bytearray(560)
        struct.pack_into('<I', blob, 0, 16 if isdir else 0)
        struct.pack_into('<I', blob, 32, size)
        name = text.encode('utf-16le')
        blob[40:40+len(name)] = name
        self.uc.mem_write(p, bytes(blob))

    def call(self, function, *args):
        self.uc.reg_write(UC_ARM_REG_SP, STACK+0x1f000)
        self.uc.reg_write(UC_ARM_REG_LR, STOP)
        for i, r in enumerate(REGS):
            self.uc.reg_write(r, args[i] if i < len(args) else 0)
        self.uc.emu_start(self.address(function), STOP+4, count=4000000)

    def key_press(self, vk, message=0x100):
        self.call('procedure', 9, message, 0 if message == 0x312 else vk, vk << 16 if message == 0x312 else 0)

    def select(self, name):
        for i in range(self.integer('count')):
            if self.item_name(i) == name:
                self.uc.mem_write(self.address('selected'), struct.pack('<I', i))
                return
        raise AssertionError('Missing fixture '+name)

    def menu(self, index):
        self.key_press(VK_HOME)
        assert self.integer('mode') == M_MENU
        for _ in range(index):
            self.key_press(VK_DOWN)
        self.key_press(VK_RETURN)

    def type_keys(self, alphabet, text):
        for ch in text:
            idx = alphabet.index(ch)
            while self.integer('editKey') % 10 != idx % 10:
                self.key_press(VK_LEFT if (idx % 10) < (self.integer('editKey') % 10) else VK_RIGHT)
            while self.integer('editKey')//10 != idx//10:
                self.key_press(VK_UP if idx//10 < self.integer('editKey')//10 else VK_DOWN)
            self.key_press(VK_RETURN)

    def paint(self):
        self.screen = []
        self.call('procedure', 9, 0x0f, 0, 0)
        return [text for _, text in self.screen]


TEXT_KEYS = 'abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-. ()'
HEX_KEYS = '0123456789ABCDEF'


def enter(m, root_index, *names):
    m.uc.mem_write(m.address('selected'), struct.pack('<I', root_index))
    m.key_press(VK_RETURN)
    for name in names:
        m.select(name)
        m.key_press(VK_RETURN)


def tests(base):
    results = []

    def run(name, fn):
        m = Machine(base)
        m.call('refresh')
        fn(m)
        results.append(name)

    def startup(m):
        m.call('entry')
        assert ('CreateWindowExW', 240, 320) in m.calls
        assert m.files.get(BOOT) == SCRIPT and TEMP not in m.files
        assert m.integer('bootState') == 1
        assert ('ExitThread', 0) in m.calls

    def rootlist(m):
        assert m.integer('count') == 4
        assert m.item_name(0) == HKCR and m.item_name(2) == HKLM

    def navigate(m):
        m.uc.mem_write(m.address('selected'), struct.pack('<I', 2))
        m.key_press(VK_RETURN)
        assert m.integer('curRoot') == 2 and m.getstr('curPath') == ''
        m.select('Software')
        m.key_press(VK_RETURN)
        assert m.getstr('curPath') == 'Software'
        m.select('Test')
        m.key_press(VK_RETURN)
        assert m.getstr('curPath') == 'Software\\Test'
        names = [m.item_name(i) for i in range(m.integer('count'))]
        assert names == ['Str', 'Expand', 'Num', 'Blob', 'Multi'], names
        assert m.item_field(2, 'kind') == K_VALUE
        m.key_press(VK_BACK)
        assert m.getstr('curPath') == 'Software'
        m.key_press(VK_BACK)
        assert m.getstr('curPath') == ''
        m.key_press(VK_BACK)
        assert m.signed('curRoot') == -1

    def previews(m):
        enter(m, 2, 'Software', 'Test')
        lines = m.paint()
        assert 'SZ  Str = hello' in lines, lines
        assert 'EXP Expand = %PATH%' in lines, lines
        assert 'DW  Num = 00000001' in lines, lines
        assert 'BIN Blob = 01 02 03' in lines, lines
        assert 'MSZ Multi = a' in lines, lines
        assert 'HKEY_LOCAL_MACHINE\\Software\\Test' in lines, lines

    def windows_menu(m):
        m.key_press(VK_LWIN, 0x104)
        assert m.integer('mode') == M_MENU
        m.key_press(VK_BACK)
        assert m.integer('mode') == M_VIEW
        m.key_press(VK_UP)
        assert m.integer('mode') == M_MENU
        m.key_press(VK_LWIN)
        assert m.integer('mode') == M_VIEW

    def edit_dword(m):
        enter(m, 2, 'Software', 'Test')
        m.select('Num')
        m.menu(4)
        assert m.integer('mode') == M_EDIT
        assert m.getstr('editBuf') == '00000001'
        for _ in range(4):
            m.key_press(VK_BACK)
        assert m.getstr('editBuf') == '0000'
        m.type_keys(HEX_KEYS, 'FF')
        assert m.getstr('editBuf') == '0000FF'
        m.key_press(VK_PLAY)
        assert ('RegSetValueExW', HKLM+'\\Software\\Test', 'Num', REG_DWORD, b'\xff\x00\x00\x00') in m.calls
        assert m.reg[HKLM+'\\Software\\Test']['val']['Num'] == (REG_DWORD, b'\xff\x00\x00\x00')
        assert m.integer('mode') == M_VIEW

    def edit_text(m):
        enter(m, 2, 'Software', 'Test')
        m.select('Str')
        m.menu(4)
        assert m.getstr('editBuf') == 'hello'
        m.key_press(VK_BACK), m.key_press(VK_BACK)
        m.key_press(VK_PLAY)
        assert m.reg[HKLM+'\\Software\\Test']['val']['Str'] == (REG_SZ, w16('hel'))

    def edit_cancel(m):
        enter(m, 2, 'Software', 'Test')
        m.select('Str')
        m.menu(4)
        m.key_press(VK_BACK)
        m.key_press(VK_LWIN)
        assert m.integer('mode') == M_VIEW
        assert m.reg[HKLM+'\\Software\\Test']['val']['Str'] == (REG_SZ, w16('hello'))
        assert not [c for c in m.calls if c[0] == 'RegSetValueExW']

    def new_subkey(m):
        enter(m, 2, 'Software')
        m.menu(2)
        assert m.integer('mode') == M_EDIT
        m.type_keys(TEXT_KEYS, 'Added')
        m.key_press(VK_PLAY)
        assert m.integer('mode') == M_VIEW
        assert 'Added' in m.reg[HKLM+'\\Software']['sub']
        assert 'Added' in [m.item_name(i) for i in range(m.integer('count'))]

    def new_value(m):
        enter(m, 2, 'Software')
        m.menu(3)
        assert m.integer('mode') == M_CHOOSE
        m.key_press(VK_DOWN), m.key_press(VK_DOWN)
        m.key_press(VK_RETURN)
        assert m.integer('mode') == M_EDIT
        m.type_keys(TEXT_KEYS, 'Flag')
        m.key_press(VK_PLAY)
        assert m.getstr('editBuf') == ''
        m.type_keys(HEX_KEYS, '2A')
        assert m.getstr('editBuf') == '2A'
        m.key_press(VK_PLAY)
        assert m.reg[HKLM+'\\Software']['val']['Flag'] == (REG_DWORD, b'\x2a\x00\x00\x00')

    def new_empty_string(m):
        enter(m, 2, 'Software')
        m.menu(3)
        m.key_press(VK_RETURN)
        m.type_keys(TEXT_KEYS, 'default')
        m.key_press(VK_PLAY)
        assert m.integer('mode') == M_EDIT and m.getstr('editBuf') == ''
        m.key_press(VK_PLAY)
        assert m.integer('mode') == M_VIEW
        assert m.reg[HKLM+'\\Software']['val']['default'] == (REG_SZ, w16(''))

    def delete_default_is_no(m):
        enter(m, 2, 'Software')
        m.select('Test')
        m.menu(5)
        assert m.integer('mode') == M_CONFIRM and m.integer('confirmYes') == 0
        m.key_press(VK_RETURN)
        assert HKLM+'\\Software\\Test' in m.reg
        assert not [c for c in m.calls if c[0] == 'RegDeleteKeyW']

    def delete_value(m):
        enter(m, 2, 'Software', 'Test')
        m.select('Str')
        m.menu(5)
        m.key_press(VK_RIGHT)
        m.key_press(VK_RETURN)
        assert 'Str' not in m.reg[HKLM+'\\Software\\Test']['val']
        m.call('refresh')

    def delete_key(m):
        enter(m, 2, 'Software')
        m.select('Test')
        m.menu(5)
        m.key_press(VK_RIGHT)
        m.key_press(VK_RETURN)
        assert ('RegDeleteKeyW', HKLM+'\\Software\\Test') in m.calls
        assert HKLM+'\\Software\\Test' not in m.reg

    def import_reg(m):
        m.files[HOME+'\\sample.reg'] = b'\xff\xfe'+(
            'REGEDIT4\r\n\r\n'
            '[HKEY_LOCAL_MACHINE\\Software\\Imported]\r\n'
            '"Text"="value"\r\n'
            '"Dword"=dword:0000002a\r\n'
            '"Binary"=hex:01,02,03\r\n'
            '"Expand"=hex(2):25,00,50,00,41,00,54,00,48,00,25,00,00,00\r\n'
            '\r\n'
            '[HKEY_CURRENT_USER\\Flags]\r\n'
            '@="root"\r\n'
            '"Long"=hex:00,01,02,03,04,05,06,07,08,09,0a,0b,0c,0d,0e,0f,\\\r\n'
            '  10,11\r\n').encode('utf-16le')
        m.menu(6)
        assert m.integer('mode') == M_PICK
        m.select('sample.reg')
        m.key_press(VK_RETURN)
        assert m.integer('mode') == M_CONFIRM
        m.key_press(VK_RIGHT)
        m.key_press(VK_RETURN)
        assert m.reg[HKLM+'\\Software\\Imported']['val']['Text'] == (REG_SZ, w16('value'))
        assert m.reg[HKLM+'\\Software\\Imported']['val']['Dword'] == (REG_DWORD, b'\x2a\x00\x00\x00')
        assert m.reg[HKLM+'\\Software\\Imported']['val']['Binary'] == (REG_BINARY, b'\x01\x02\x03')
        assert m.reg[HKLM+'\\Software\\Imported']['val']['Expand'] == (REG_EXPAND_SZ, w16('%PATH%'))
        assert m.reg[HKCU+'\\Flags']['val'][''] == (REG_SZ, w16('root'))
        assert m.reg[HKCU+'\\Flags']['val']['Long'] == (REG_BINARY, bytes(range(0x12)))
        assert m.integer('importKeys') == 2 and m.integer('importValues') == 6
        assert m.integer('importErrors') == 0

    def import_ansi_and_errors(m):
        m.files[HOME+'\\ansi.reg'] = (
            'REGEDIT4\n'
            '[HKEY_UNKNOWN\\Nope]\n'
            '"A"="1"\n'
            '[HKEY_LOCAL_MACHINE\\Ok]\n'
            '"B"="2"\n'
            '; comment\n'
            'garbage line\n').encode('ascii')
        m.menu(6)
        m.select('ansi.reg')
        m.key_press(VK_RETURN)
        m.key_press(VK_RIGHT)
        m.key_press(VK_RETURN)
        assert m.reg[HKLM+'\\Ok']['val']['B'] == (REG_SZ, w16('2'))
        assert m.integer('importErrors') == 1
        assert m.integer('mode') == M_INFO
        m.key_press(VK_RETURN)
        assert m.integer('mode') == M_VIEW

    def export_key(m):
        enter(m, 2, 'Software', 'Test')
        m.menu(7)
        assert m.integer('mode') == M_PICK
        assert m.item_name(0) == '* use this folder *'
        m.key_press(VK_RETURN)
        assert m.integer('mode') == M_VIEW
        text = m.files[HOME+'\\Test.reg'].decode('utf-16le')
        assert text.startswith('\ufeffREGEDIT4'), repr(text[:20])
        assert '[HKEY_LOCAL_MACHINE\\Software\\Test]' in text
        assert '"Str"="hello"' in text
        assert '"Num"=dword:00000001' in text
        assert '"Blob"=hex:01,02,03' in text
        assert '"Multi"=hex(7):61,00,00,00,62,00,00,00' in text
        assert '"Expand"=hex(2):25,00,50,00,41,00,54,00,48,00,25,00,00,00' in text

    def export_all_avoids_overwrite(m):
        m.menu(8)
        m.key_press(VK_RETURN)
        assert HOME+'\\registry.reg' in m.files
        text = m.files[HOME+'\\registry.reg'].decode('utf-16le')
        assert '[HKEY_LOCAL_MACHINE]' in text and '[HKEY_CURRENT_USER\\ControlPanel]' in text
        m.menu(8)
        m.key_press(VK_RETURN)
        assert HOME+'\\registry-1.reg' in m.files
        m.menu(8)
        m.key_press(VK_RETURN)
        assert HOME+'\\registry-2.reg' in m.files

    def boot_script_preserved(m):
        m.files[BOOT] = b'keep me'
        m.call('entry')
        assert m.files[BOOT] == b'keep me'
        assert m.integer('bootState') == 2
        assert not [c for c in m.calls if c[0] == 'DeleteFileW']

    def boot_script_forced(m):
        m.files[BOOT] = b'old'
        m.menu(9)
        assert m.files[BOOT] == SCRIPT
        assert m.integer('bootState') == 1
        assert TEMP not in m.files

    def launch_filer(m):
        m.files[HOME+'\\KeyFiler.exe'] = b'MZ'
        m.menu(10)
        assert ('CreateProcessW', HOME+'\\KeyFiler.exe') in m.calls
        del m.files[HOME+'\\KeyFiler.exe']
        m.menu(10)
        assert 'not found' in m.getstr('statusText')

    def picker_navigates(m):
        m.menu(8)
        assert m.getstr('pickDir') == HOME
        assert m.item_name(0) == '* use this folder *'
        m.key_press(VK_BACK)
        assert m.getstr('pickDir') == '\\Hard Disk2'
        m.select('Music')
        m.key_press(VK_RETURN)
        assert m.getstr('pickDir') == '\\Hard Disk2\\Music'
        m.key_press(VK_BACK)
        assert m.getstr('pickDir') == '\\Hard Disk2'
        m.key_press(VK_BACK)
        assert m.getstr('pickDir') == '\\'
        m.key_press(VK_BACK)
        assert m.getstr('pickDir') == '\\'
        assert 'Already at root' in m.getstr('statusText')

    def mutation_guarded_at_roots(m):
        m.menu(2)
        assert m.integer('mode') == M_VIEW and 'Select a key' in m.getstr('statusText')
        m.menu(4)
        assert m.integer('mode') == M_VIEW
        m.menu(5)
        assert m.integer('mode') == M_VIEW

    def every_screen_paints(m):
        enter(m, 2, 'Software', 'Test')
        assert 'SZ  Str = hello' in m.paint()
        m.select('Str')
        m.menu(5)
        lines = m.paint()
        assert 'DELETE VALUE' in lines and 'Str' in lines, lines
        m.key_press(VK_ESCAPE)
        m.menu(4)
        lines = m.paint()
        assert 'Edit value data' in lines and 'BS' in lines and 'hello' in lines, lines
        m.key_press(VK_LWIN)
        m.menu(3)
        assert 'REG_SZ  text' in m.paint()
        m.key_press(VK_ESCAPE)
        m.key_press(VK_HOME)
        assert 'Refresh' in m.paint() and 'Parent key' in m.paint()
        m.key_press(VK_ESCAPE)
        m.menu(6)
        assert 'Folder picker' in m.paint()
        m.key_press(VK_ESCAPE)
        assert m.integer('mode') == M_VIEW
        m.menu(1)
        assert 'HKEY_LOCAL_MACHINE\\Software' in m.paint()
        m.menu(1)
        assert 'HKEY_LOCAL_MACHINE' in m.paint()
        m.menu(2)
        assert m.integer('mode') == M_EDIT
        assert 'New subkey name' in m.paint()
        m.key_press(VK_LWIN)
        assert m.integer('mode') == M_VIEW

    def empty_key_paints(m):
        enter(m, 3)
        lines = m.paint()
        assert 'HKEY_USERS' in lines and 'Item 0 / 0' in lines, lines
        assert m.integer('count') == 0

    for name, fn in [
        ('Startup writes the next-boot CEScript and exits cleanly', startup),
        ('Registry root chooser lists four roots', rootlist),
        ('OK enters the root, subkeys and Back walks to the parent', navigate),
        ('Value preview text for SZ, DWORD, BINARY and MULTI_SZ', previews),
        ('Windows key and top-of-list Up open the menu', windows_menu),
        ('DWORD editor types hex digits, erases and saves', edit_dword),
        ('String editor erases and saves UTF-16 text', edit_text),
        ('Windows key cancels an edit without writing', edit_cancel),
        ('New subkey is created and listed', new_subkey),
        ('New DWORD value goes through type, name and data steps', new_value),
        ('New string value with empty data is written', new_empty_string),
        ('Delete defaults to No and leaves the key', delete_default_is_no),
        ('Delete value removes only that value', delete_value),
        ('Delete key removes the subkey after Yes', delete_key),
        ('UTF-16 .reg import with dword, hex, hex(2) and continuation', import_reg),
        ('ANSI .reg import reports unknown roots and bad lines', import_ansi_and_errors),
        ('Export this key writes REGEDIT4 text', export_key),
        ('Export all writes registry.reg and never overwrites', export_all_avoids_overwrite),
        ('Existing CEScript is preserved untouched', boot_script_preserved),
        ('Make next boot rewrites the CEScript', boot_script_forced),
        ('Launch Key Filer runs the EXE and reports a missing file', launch_filer),
        ('Folder picker enters directories and walks up to the root', picker_navigates),
        ('Mutating actions are refused on the root chooser', mutation_guarded_at_roots),
        ('List, menu, editor, choose, picker and info screens all paint', every_screen_paints),
        ('A key with no children paints an empty list', empty_key_paints),
    ]:
        run(name, fn)
    return results


if __name__ == '__main__':
    report = {'scope': 'Actual ARM PE execution with simulated CE APIs; not real-device validation',
              'sha256': hashlib.sha256((HERE/'generated/RegEdit.exe').read_bytes()).hexdigest(), 'runs': []}
    for base in (0x10000, 0x210000):
        cases = tests(base)
        report['runs'].append({'image_base': hex(base), 'passed': len(cases), 'cases': cases})
    (HERE/'generated/emulation-report.json').write_text(json.dumps(report, indent=2)+'\n')
    print(json.dumps(report, indent=2))
