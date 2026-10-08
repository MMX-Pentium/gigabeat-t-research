"""List candidate setting names and registry paths inside a CE VNC binary."""
from pathlib import Path
import argparse, re
import pefile

ROOT = Path(__file__).resolve().parents[2]
KEYWORD = re.compile(
    r'RealVNC|SecurityTypes|ReverseSecurity|Password|Query[A-Za-z]*|PortNumber|HTTPPort|'
    r'LocalHost|Hosts|WinVNC|VncAuth|Software\\|CurrentVersion|Settings', re.I)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('binary', nargs='?', type=Path, default=ROOT/'tools/vnc_rev/winvnc.exe')
    parser.add_argument('--filter', default=None, help='extra regular expression')
    args = parser.parse_args()
    pe = pefile.PE(str(args.binary))
    base = pe.OPTIONAL_HEADER.ImageBase
    sections = [(s.VirtualAddress, s.PointerToRawData, s.SizeOfRawData) for s in pe.sections]

    def va(offset):
        for rva, raw, size in sections:
            if raw <= offset < raw+size:
                return base+rva+(offset-raw)
        return None

    extra = re.compile(args.filter, re.I) if args.filter else None
    blob = args.binary.read_bytes()
    seen = set()
    found = []
    for match in re.finditer(rb'(?:[\x20-\x7e]\x00){4,}', blob):
        found.append(('utf16', match.start(), match.group().decode('utf-16le')))
    for match in re.finditer(rb'[\x20-\x7e]{5,}', blob):
        text = match.group().decode('latin1')
        if len(re.findall(r'[A-Za-z]', text)) < 4:
            continue
        found.append(('ascii', match.start(), text))
    for kind, offset, text in found:
        if not KEYWORD.search(text) and not (extra and extra.search(text)):
            continue
        key = (kind, text)
        if key in seen:
            continue
        seen.add(key)
        print('%-6s file=%08x va=%s  %s' % (kind, offset, '0x%08x' % va(offset) if va(offset) else '?', text))


if __name__ == '__main__':
    main()
