"""Measure how many arguments each coredll registry API takes, from the ARM code.

The stack-argument count is read off the prologue: incoming arguments beyond r3
live at [sp + push_size + frame_size]. The highest such offset the function reads
or writes tells how many stack arguments the real implementation expects.
"""
from pathlib import Path
import argparse, re
import capstone, pefile

ROOT = Path(__file__).resolve().parents[2]

# name -> argument count declared in ce_abi.h
DECLARED = {
    'RegOpenKeyExW': 5, 'RegCreateKeyExW': 9, 'RegCloseKey': 1, 'RegEnumKeyExW': 8,
    'RegEnumValueW': 8, 'RegQueryValueExW': 6, 'RegSetValueExW': 6, 'RegDeleteKeyW': 2,
    'RegDeleteValueW': 2, 'RegFlushKey': 1, 'RegQueryInfoKeyW': 12,
}


def number(text):
    text = text.strip().lstrip('#')
    return int(text, 16) if text.startswith('0x') else int(text, 10)


def measure(pe, md, rva, limit):
    section = next(s for s in pe.sections if s.VirtualAddress <= rva < s.VirtualAddress+s.Misc_VirtualSize)
    offset = section.PointerToRawData+(rva-section.VirtualAddress)
    push, frame, top = 0, 0, -1
    for insn in md.disasm(pe.__data__[offset:offset+limit], pe.OPTIONAL_HEADER.ImageBase+rva):
        if insn.address-pe.OPTIONAL_HEADER.ImageBase-rva > 0x60:
            break
        if insn.mnemonic == 'push':
            match = re.search(r'\{([^}]*)\}', insn.op_str)
            if match:
                push = 4*len([part for part in match.group(1).split(',') if part.strip()])
        if insn.mnemonic == 'sub' and insn.op_str.startswith('sp, sp'):
            frame = number(insn.op_str.split(',')[-1])
        match = re.search(r'\[sp, #([^\]]+)\]', insn.op_str)
        if match:
            top = max(top, number(match.group(1)))
    base = push+frame
    if top < base:
        return 0
    return (top-base)//4+1


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--coredll', type=Path, default=ROOT/'gbt_update_1_2_us/FW/nkbin_dump/coredll.dll')
    args = parser.parse_args()
    pe = pefile.PE(str(args.coredll))
    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
    exported = {s.name.decode(): s.address for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.name}
    failures = 0
    for name in sorted(DECLARED):
        expect = max(0, DECLARED[name]-4)
        if name not in exported:
            print(f'{name:18} not exported by this firmware')
            failures += 1
            continue
        found = measure(pe, md, exported[name], 0x300)
        ok = found == expect
        print(f'{name:18} declared={DECLARED[name]:2} stack args: header={expect} firmware={found} {"ok" if ok else "MISMATCH"}')
        failures += 0 if ok else 1
    raise SystemExit(1 if failures else 0)


if __name__ == '__main__':
    main()
