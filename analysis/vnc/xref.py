"""Locate ARM/Thumb code that loads a given virtual address in a CE binary."""
from pathlib import Path
import argparse, struct
import capstone, pefile

ROOT = Path(__file__).resolve().parents[2]


class Image:
    def __init__(self, path):
        self.pe = pefile.PE(str(path))
        self.blob = Path(path).read_bytes()
        self.base = self.pe.OPTIONAL_HEADER.ImageBase
        self.sections = []
        for section in self.pe.sections:
            self.sections.append((self.base+section.VirtualAddress, section.PointerToRawData, section.SizeOfRawData))

    def read(self, va, size):
        for start, raw, length in self.sections:
            if start <= va < start+length:
                offset = raw+(va-start)
                return self.blob[offset:offset+size]
        return b''

    def literals(self, target):
        hits = []
        for start, raw, length in self.sections:
            data = self.blob[raw:raw+length]
            for i in range(0, len(data)-3, 2):
                if struct.unpack_from('<I', data, i)[0] == target:
                    hits.append(start+i)
        return hits


def literal_refs(image, target, thumb=True):
    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB if thumb else capstone.CS_MODE_ARM)
    md.detail = False
    refs = []
    for pool in image.literals(target):
        code = image.read(pool-64, 64)
        for insn in md.disasm(code, pool-64):
            if insn.mnemonic.startswith('ldr') and 'pc' in insn.op_str and '[' in insn.op_str:
                try:
                    imm = int(insn.op_str.split('#')[1].rstrip(']'), 0)
                except (IndexError, ValueError):
                    continue
                align = (insn.address+4) & ~3 if thumb else (insn.address+8)
                if align+imm == pool:
                    refs.append((insn.address, insn.mnemonic, insn.op_str, pool))
    return refs


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('binary', type=Path)
    parser.add_argument('targets', nargs='*', help='virtual addresses in hex')
    parser.add_argument('--arm', action='store_true', help='disassemble as ARM instead of Thumb')
    parser.add_argument('--window', type=int, default=96)
    parser.add_argument('--dump', nargs=2, metavar=('START', 'END'), help='disassemble a VA range')
    parser.add_argument('--words', nargs=2, metavar=('START', 'COUNT'), help='dump 32-bit words, resolving pointers')
    parser.add_argument('--bl', metavar='TARGET', help='list ARM BL/BLX call sites to a VA')
    parser.add_argument('--ldr', metavar='POOL', help='find ARM ldr pc-relative loads of a pool entry')
    args = parser.parse_args()
    image = Image(args.binary)
    mode = capstone.CS_MODE_ARM if args.arm else capstone.CS_MODE_THUMB
    if args.dump:
        start, end = int(args.dump[0], 16), int(args.dump[1], 16)
        md = capstone.Cs(capstone.CS_ARCH_ARM, mode)
        address = start
        while address < end:
            step = 2 if mode == capstone.CS_MODE_THUMB else 4
            word = image.read(address, step)
            if len(word) < step:
                break
            decoded = list(md.disasm(word, address))
            if not decoded:
                print('  0x%08x  .word 0x%08x' % (address, struct.unpack('<I', word)[0]))
                address += step
                continue
            insn = decoded[0]
            print('  0x%08x  %-8s %s' % (insn.address, insn.mnemonic, insn.op_str))
            address += insn.size
        return
    if args.words:
        start, count = int(args.words[0], 16), int(args.words[1])
        for index in range(count):
            address = start+index*4
            raw = image.read(address, 4)
            if len(raw) < 4:
                break
            value = struct.unpack('<I', raw)[0]
            hint = ''
            for candidate, width in ((value, 1), (value & ~1, 1)):
                text = image.read(candidate, 48)
                if text and (text[1:2] == b'\0' or text[0:1].isalnum()):
                    body = text.split(b'\0\0')[0]
                    if 2 < len(body) < 48 and all(32 <= b < 127 or b == 0 for b in body):
                        hint = repr(body.replace(b'\0', b'').decode('latin1'))
                        break
            print('  0x%08x  %08x  %s' % (address, value, hint))
        return
    if args.bl:
        target = int(args.bl, 16)
        for start, raw, length in image.sections:
            data = image.blob[raw:raw+length]
            for i in range(0, len(data)-3, 4):
                word = struct.unpack_from('<I', data, i)[0]
                address = start+i
                if word & 0xff000000 == 0xeb000000:
                    imm = word & 0x00ffffff
                    if imm & 0x00800000:
                        imm -= 0x01000000
                    if address+8+imm*4 == target:
                        print('  bl  0x%08x -> 0x%08x' % (address, target))
                elif word & 0xfe000000 == 0xfa000000:
                    h = (word >> 23) & 2
                    imm = word & 0x00ffffff
                    if imm & 0x00800000:
                        imm -= 0x01000000
                    if address+8+imm*4+h == target:
                        print('  blx 0x%08x -> 0x%08x' % (address, target))
        return
    if args.ldr:
        pool = int(args.ldr, 16)
        md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
        for address in range(pool-4096, pool, 4):
            word = image.read(address, 4)
            if len(word) < 4:
                continue
            for insn in md.disasm(word, address):
                if insn.mnemonic == 'ldr' and insn.op_str.startswith('r') and '[pc' in insn.op_str:
                    try:
                        imm = int(insn.op_str.split('#')[1].rstrip(']'), 0)
                    except (IndexError, ValueError):
                        continue
                    if address+8+imm == pool:
                        print('  ldr 0x%08x  %s %s  -> pool 0x%08x' % (address, insn.mnemonic, insn.op_str, pool))
        return
    for text in args.targets:
        target = int(text, 16)
        print('== %s -> 0x%08x  %r' % (text, target, image.read(target, 64).split(b'\0\0')[0][:64]))
        refs = literal_refs(image, target, not args.arm)
        for address, mnemonic, operands, pool in refs:
            print('   ref at 0x%08x  %s %s  (pool 0x%08x)' % (address, mnemonic, operands, pool))
        if not refs:
            print('   no literal-pool reference found')


if __name__ == '__main__':
    main()
