"""Run DiskDump's ARM PE with CE API stubs; no physical device is accessed."""
from pathlib import Path
import struct
import pefile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC
from build import ELF, BASE

HERE = Path(__file__).resolve().parent
STOP, STUB, STACK = 0x700000, 0x710000, 0x800000
ROOT_FILES = [("Hard Disk", 0x10, 0), ("Hard Disk2", 0x10, 0)]
HD_FILES = [("nk.bin", 0, 123), ("eboot.bin", 0, 456)]


class Machine:
    def __init__(self):
        elf = ELF(HERE / 'generated/diskdump.elf')
        self.syms = elf.symbols()
        pe = pefile.PE(str(HERE / 'generated/DiskDump.exe'))
        pe.relocate_image(BASE)
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        size = (pe.OPTIONAL_HEADER.SizeOfImage + 4095) & ~4095
        self.uc.mem_map(BASE, size)
        self.uc.mem_write(BASE, pe.get_memory_mapped_image())
        self.uc.mem_map(STOP, 0x20000)
        self.uc.mem_map(STACK, 0x20000)
        names = {v: k for k, v in (__import__('json').loads((HERE / 'generated/build-report.json').read_text())['imports']).items()}
        self.api = {}
        for i, imp in enumerate(pe.DIRECTORY_ENTRY_IMPORT[0].imports):
            addr = STUB + i * 4
            self.api[addr] = names[imp.ordinal]
            self.uc.mem_write(imp.address, struct.pack('<I', addr))
        self.calls = []
        self.contents = {}
        self.handles = {}
        self.error = 0
        self.search = []
        self.uc.hook_add(UC_HOOK_CODE, self.hook)

    def string(self, p):
        out = bytearray()
        for _ in range(1024):
            ch = bytes(self.uc.mem_read(p, 2))
            if ch == b'\0\0':
                return out.decode('utf-16le')
            out.extend(ch)
            p += 2
        raise AssertionError('Unterminated CE string')

    def arg(self, n):
        if n < 4:
            return self.uc.reg_read([UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3][n])
        return struct.unpack('<I', self.uc.mem_read(self.uc.reg_read(UC_ARM_REG_SP) + (n - 4) * 4, 4))[0]

    def fill_find(self, p, name, attr, size):
        b = bytearray(560)
        struct.pack_into('<I', b, 0, attr)
        struct.pack_into('<I', b, 32, size)
        enc = name.encode('utf-16le')
        b[40:40 + len(enc)] = enc
        self.uc.mem_write(p, bytes(b))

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
        elif name == 'FindFirstFileW':
            pattern = self.string(self.arg(0))
            pool = ROOT_FILES if pattern == '\\*' else HD_FILES
            self.search = list(pool)
            if self.search:
                n, a, s = self.search.pop(0)
                self.fill_find(self.arg(1), n, a, s)
                ret = 44
            else:
                self.error = 2
                ret = 0xffffffff
        elif name == 'FindNextFileW':
            if self.search:
                n, a, s = self.search.pop(0)
                self.fill_find(self.arg(1), n, a, s)
                ret = 1
            else:
                self.error = 18
                ret = 0
        elif name == 'FindClose':
            ret = 1
        elif name == 'GetFileAttributesW':
            ret = 0xffffffff
            self.error = 2
        elif name == 'CopyFileW':
            src, dst, refuse = self.string(self.arg(0)), self.string(self.arg(1)), self.arg(2)
            self.calls.append(('CopyFileW', src, dst, refuse))
            ret = 1
        elif name == 'CreateDirectoryW':
            self.calls.append(('CreateDirectoryW', self.string(self.arg(0))))
            ret = 1
        elif name == 'CreateFileW':
            path = self.string(self.arg(0))
            self.calls.append(('CreateFileW', path))
            ret = 55 + len(self.handles)
            self.handles[ret] = path
            self.contents[path] = b''
        elif name == 'WriteFile':
            handle, buffer, requested, written = self.arg(0), self.arg(1), self.arg(2), self.arg(3)
            amount = requested
            self.contents[self.handles[handle]] += bytes(self.uc.mem_read(buffer, amount))
            self.uc.mem_write(written, struct.pack('<I', amount))
        elif name == 'FlushFileBuffers':
            self.calls.append(('FlushFileBuffers', self.arg(0)))
            ret = 1
        elif name == 'CloseHandle':
            ret = 1
        elif name == 'MoveFileW':
            self.calls.append(('MoveFileW', self.string(self.arg(0)), self.string(self.arg(1))))
            ret = 1
        elif name == 'DeleteFileW':
            self.calls.append(('DeleteFileW', self.string(self.arg(0))))
            ret = 1
        elif name == 'ExitThread':
            uc.emu_stop()
            return
        self.uc.reg_write(UC_ARM_REG_R0, ret & 0xffffffff)
        self.uc.reg_write(UC_ARM_REG_PC, self.uc.reg_read(UC_ARM_REG_LR))

    def run(self):
        self.uc.reg_write(UC_ARM_REG_SP, STACK + 0x10000)
        self.uc.reg_write(UC_ARM_REG_LR, STOP)
        self.uc.emu_start(self.syms['entry'][0] + BASE - BASE, STOP)


def main():
    m = Machine()
    m.run()
    copies = [c for c in m.calls if c[0] == 'CopyFileW']
    assert any(c[0] == 'CreateDirectoryW' and c[1] == '\\Hard Disk2\\apps\\DiskDump' for c in m.calls), m.calls
    assert ('CopyFileW', '\\Hard Disk\\nk.bin', '\\Hard Disk2\\apps\\DiskDump\\nk.bin', 0) in copies, copies
    assert ('CopyFileW', '\\Hard Disk\\eboot.bin', '\\Hard Disk2\\apps\\DiskDump\\eboot.bin', 0) in copies, copies
    manifest = m.contents.get('\\Hard Disk2\\apps\\DiskDump\\manifest.txt', b'')
    text = manifest.decode('utf-16le')
    assert 'DiskDump report' in text, text
    assert 'nk.bin' in text and 'copied' in text, text
    script = m.contents.get('\\Hard Disk2\\firmware\\DiskDump.CEScript.tmp', b'')
    assert b'KeyFiler.exe' in script, script
    assert ('MoveFileW', '\\Hard Disk2\\firmware\\DiskDump.CEScript.tmp', '\\Hard Disk2\\firmware\\CEScript') in m.calls, m.calls
    print('DiskDump emulation OK:', len(copies), 'copies, manifest', len(text), 'chars')


if __name__ == '__main__':
    main()
