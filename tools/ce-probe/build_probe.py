"""Build a tiny ARM Windows CE PE and verify it against the extracted firmware."""
from pathlib import Path
import argparse
import hashlib
import json
import struct

ROOT = Path(__file__).resolve().parents[2]
BASE = 0x10000
APIS = {'CreateFileW': 168, 'WriteFile': 171, 'CloseHandle': 553,
        'MessageBoxW': 858, 'ExitThread': 6}
MARKER = b'CEScript EXE test succeeded\r\n'
PATH = '\\Hard Disk2\\firmware\\CodexProbe.ok'

def u32(v):
    return struct.pack('<I', v)

def align(v, a):
    return (v + a - 1) & -a

def build(machine=0x1c0):
    data = bytearray()
    addresses = {}
    def add(name, payload):
        addresses[name] = BASE + 0x2000 + len(data)
        data.extend(payload)
        data.extend(bytes((-len(data)) % 4))
    def wide(s):
        return (s + '\0').encode('utf-16le')
    add('path', wide(PATH))
    add('marker', MARKER)
    add('success', wide('CEScript EXE test succeeded'))
    add('failure', wide('EXE started, but marker file creation failed'))
    add('title', wide('gigabeat T / CodexProbe'))
    add('written', bytes(4))
    imports = bytearray(40)
    dll_rva = 0x3000 + len(imports)
    imports.extend(b'coredll.dll\0')
    imports.extend(bytes((-len(imports)) % 4))
    ilt_rva = 0x3000 + len(imports)
    thunk = b''.join(u32(0x80000000 | n) for n in APIS.values()) + bytes(4)
    imports.extend(thunk)
    iat_rva = 0x3000 + len(imports)
    imports.extend(thunk)
    struct.pack_into('<5I', imports, 0, ilt_rva, 0, 0, dll_rva, iat_rva)
    for i, name in enumerate(APIS):
        addresses[name] = BASE + iat_rva + i * 4

    words, literals, labels, branches = [], [], {}, []
    def emit(x):
        words.append(x)
    def label(name):
        labels[name] = len(words) * 4
    def load(reg, name):
        literals.append((len(words), reg, addresses[name]))
        emit(0)
    def branch(name, condition=0xe):
        branches.append((len(words), name, condition))
        emit(0)
    def call(name):
        load(12, name)
        emit(0xe59cc000)  # ldr ip, [ip]
        emit(0xe1a0e00f)  # mov lr, pc: returns after the following bx
        emit(0xe12fff1c)  # bx ip
    emit(0xe92d40f0)  # push r4-r7,lr
    emit(0xe24dd01c)  # sub sp,sp,28 (48 total, preserves 8-byte alignment)
    load(0, 'path')
    emit(0xe3a01101)  # mov r1,#0x40000000 GENERIC_WRITE
    emit(0xe3a02000)
    emit(0xe3a03000)
    emit(0xe3a04002)  # CREATE_ALWAYS
    emit(0xe58d4000)
    emit(0xe3a04080)  # FILE_ATTRIBUTE_NORMAL
    emit(0xe58d4004)
    emit(0xe3a04000)
    emit(0xe58d4008)
    call('CreateFileW')
    emit(0xe1a04000)  # save handle
    emit(0xe3700001)  # cmn r0,#1 (INVALID_HANDLE_VALUE)
    branch('failure', 0x0)
    emit(0xe3500000)
    branch('failure', 0x0)
    load(1, 'marker')
    emit(0xe3a02000 | len(MARKER))
    load(3, 'written')
    emit(0xe3a05000)
    emit(0xe58d5000)  # null OVERLAPPED
    call('WriteFile')
    emit(0xe1a05000)  # save BOOL
    emit(0xe1a00004)
    call('CloseHandle')
    emit(0xe3550000)
    branch('failure', 0x0)
    load(6, 'written')
    emit(0xe5966000)
    emit(0xe3560000 | len(MARKER))
    branch('failure', 0x1)
    load(1, 'success')
    branch('show')
    label('failure')
    load(1, 'failure')
    label('show')
    emit(0xe3a00000)
    load(2, 'title')
    emit(0xe3a03000)  # MB_OK
    call('MessageBoxW')
    emit(0xe3a00000)
    call('ExitThread')
    label('hang')
    branch('hang')  # ExitThread must not return
    code_length = len(words) * 4
    reloc_offsets = []
    for index, reg, addr in literals:
        literal_offset = len(words) * 4
        offset = literal_offset - (index * 4 + 8)
        assert 0 <= offset <= 4095
        words[index] = 0xe59f0000 | (reg << 12) | offset
        words.append(addr)
        reloc_offsets.append(0x1000 + literal_offset)
    for index, name, cond in branches:
        delta = (labels[name] - (index * 4 + 8)) // 4
        words[index] = (cond << 28) | 0x0a000000 | (delta & 0xffffff)
    code = b''.join(u32(w) for w in words)
    entries = [0x3000 | (off & 0xfff) for off in reloc_offsets]
    if len(entries) % 2:
        entries.append(0)
    reloc = struct.pack('<II', 0x1000, 8 + 2 * len(entries))
    reloc += struct.pack('<' + 'H' * len(entries), *entries)
    sections = [(b'.text', 0x1000, code, 0x60000020),
                (b'.data', 0x2000, bytes(data), 0xc0000040),
                (b'.idata', 0x3000, bytes(imports), 0xc0000040),
                (b'.reloc', 0x4000, reloc, 0x42000040)]
    headers = bytearray(0x400)
    headers[:2] = b'MZ'
    struct.pack_into('<I', headers, 0x3c, 0x80)
    headers[0x80:0x84] = b'PE\0\0'
    struct.pack_into('<HHIIIHH', headers, 0x84, machine, 4, 0, 0, 0, 224, 0x102)
    opt = 0x98
    struct.pack_into('<HBBIIIIII', headers, opt, 0x10b, 6, 1, align(len(code),512),
                     sum(align(len(s[2]),512) for s in sections[1:]), 0, 0x1000, 0x1000, 0x2000)
    struct.pack_into('<IIIHHHHHHIIIIHHIIIIII', headers, opt+28,
                     BASE, 0x1000, 0x200, 4, 0, 0, 0, 5, 0, 0,
                     0x5000, 0x400, 0, 9, 0, 0x10000, 0x1000, 0x100000, 0x1000, 0, 16)
    struct.pack_into('<II', headers, opt+96+8, 0x3000, 40)
    struct.pack_into('<II', headers, opt+96+5*8, 0x4000, len(reloc))
    struct.pack_into('<II', headers, opt+96+12*8, iat_rva, len(thunk))
    result = bytearray(headers)
    for i, (name, rva, blob, flags) in enumerate(sections):
        raw = len(result)
        struct.pack_into('<8sIIIIIIHHI', result, opt+224+i*40, name,
                         len(blob), rva, align(len(blob),512), raw, 0, 0, 0, 0, flags)
        result.extend(blob)
        result.extend(bytes((-len(result)) % 512))
    return bytes(result), code_length

def verify(blob, code_length):
    import pefile
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_LITTLE_ENDIAN
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC
    p = pefile.PE(data=blob)
    firmware = pefile.PE(str(ROOT/'gbt_update_1_2_us/FW/nkbin_dump/coredll.dll'))
    exports = {s.name.decode(): s.ordinal for s in firmware.DIRECTORY_ENTRY_EXPORT.symbols if s.name}
    for name, ordinal in APIS.items():
        assert exports[name] == ordinal, (name, exports.get(name), ordinal)
    assert p.OPTIONAL_HEADER.Subsystem == 9
    assert p.FILE_HEADER.Machine in (0x1c0, 0x1c2)
    assert [i.ordinal for i in p.DIRECTORY_ENTRY_IMPORT[0].imports] == list(APIS.values())
    assert p.DIRECTORY_ENTRY_IMPORT[0].dll == b'coredll.dll'
    disasm = list(Cs(CS_ARCH_ARM, CS_MODE_ARM|CS_MODE_LITTLE_ENDIAN).disasm(
        p.get_data(0x1000, code_length), BASE+0x1000))
    assert len(disasm)*4 == code_length
    checks = []
    for base in (BASE, 0x210000):
      for scenario in ('success', 'create_failure', 'write_failure', 'short_write'):
        relocated = pefile.PE(data=blob)
        relocated.relocate_image(base)
        uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        uc.mem_map(base, 0x5000)
        uc.mem_write(base, relocated.get_memory_mapped_image())
        stack = 0x300000
        stub = 0x400000
        uc.mem_map(stack, 0x10000)
        uc.mem_map(stub, 0x1000)
        uc.reg_write(UC_ARM_REG_SP, stack+0x10000-16)
        functions = {}
        for i, item in enumerate(relocated.DIRECTORY_ENTRY_IMPORT[0].imports):
            addr = stub+i*4
            uc.mem_write(base+(item.address-base), u32(addr))
            uc.mem_write(addr, u32(0xe12fff1e))
            functions[addr] = list(APIS)[i]
        calls, writes = [], []
        def read_wide(ptr):
            out = bytearray()
            for i in range(512):
                pair = bytes(uc.mem_read(ptr+i*2,2))
                if pair == b'\0\0':
                    return out.decode('utf-16le')
                out.extend(pair)
            raise AssertionError('Unterminated string')
        def hook(uc, address, size, user):
            if address not in functions:
                return
            name = functions[address]
            args = [uc.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
            sp = uc.reg_read(UC_ARM_REG_SP)
            assert sp % 8 == 0, ('ABI stack alignment', sp)
            calls.append(name)
            result = 1
            if name == 'CreateFileW':
                assert read_wide(args[0]) == PATH
                assert args[1:] == [0x40000000,0,0]
                assert struct.unpack('<III',uc.mem_read(sp,12)) == (2,0x80,0)
                result = 0xffffffff if scenario == 'create_failure' else 0x1234
            elif name == 'WriteFile':
                assert args[0] == 0x1234 and args[2] == len(MARKER)
                assert bytes(uc.mem_read(args[1],args[2])) == MARKER
                assert struct.unpack('<I',uc.mem_read(sp,4))[0] == 0
                writes.append(MARKER.decode())
                uc.mem_write(args[3], u32(len(MARKER)-(scenario=='short_write')))
                result = 0 if scenario=='write_failure' else 1
            elif name == 'CloseHandle':
                assert args[0] == 0x1234
            elif name == 'MessageBoxW':
                assert args[0] == 0 and args[3] == 0
                assert read_wide(args[2]) == 'gigabeat T / CodexProbe'
                expected = 'CEScript EXE test succeeded' if scenario=='success' else 'EXE started, but marker file creation failed'
                assert read_wide(args[1]) == expected
            elif name == 'ExitThread':
                assert args[0] == 0
                uc.emu_stop()
                return
            uc.reg_write(UC_ARM_REG_R0, result)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
        uc.hook_add(UC_HOOK_CODE, hook)
        uc.emu_start(base+0x1000, base+0x5000, count=1000)
        expected = ['CreateFileW','MessageBoxW','ExitThread'] if scenario=='create_failure' else list(APIS)
        assert calls == expected, calls
        checks.append({'base':hex(base),'scenario':scenario,'calls':calls,'writes':writes})
    return {'sha256':hashlib.sha256(blob).hexdigest(), 'size':len(blob),
            'machine':hex(p.FILE_HEADER.Machine), 'api_ordinals':APIS,
            'emulation':checks}, '\n'.join(f'{i.address:08x}: {i.mnemonic:8} {i.op_str}' for i in disasm)+'\n'

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=Path(__file__).parent/'generated/CodexProbe.exe')
    parser.add_argument('--machine',type=lambda x:int(x,0),choices=[0x1c0,0x1c2],default=0x1c0)
    args = parser.parse_args()
    blob, length = build(args.machine)
    report, disasm = verify(blob, length)
    args.output.parent.mkdir(parents=True,exist_ok=True)
    args.output.write_bytes(blob)
    script = b'AC_OFFLINE_FRUP_START\r\napp:\\Hard Disk2\\firmware\\CodexProbe.exe\r\n'
    args.output.with_name('CEScript').write_bytes(script)
    args.output.with_suffix('.verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    args.output.with_suffix('.disasm.txt').write_text(disasm,encoding='utf-8')
    print(json.dumps(report,indent=2))

if __name__ == '__main__':
    main()
