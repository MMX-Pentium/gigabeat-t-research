"""Resolve ordinal-only coredll imports of a CE binary against a firmware DLL."""
from pathlib import Path
import argparse
import pefile

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('binary', type=Path, default=ROOT/'tools/vnc_rev/winvnc.exe', nargs='?')
    parser.add_argument('--coredll', type=Path, default=ROOT/'gbt_update_1_2_us/FW/nkbin_dump/coredll.dll')
    parser.add_argument('--filter', default='reg')
    args = parser.parse_args()
    exports = pefile.PE(str(args.coredll))
    by_ordinal = {s.ordinal: s.name.decode() for s in exports.DIRECTORY_ENTRY_EXPORT.symbols if s.name}
    image = pefile.PE(str(args.binary))
    base = image.OPTIONAL_HEADER.ImageBase
    wanted = args.filter.lower()
    for entry in image.DIRECTORY_ENTRY_IMPORT:
        if 'coredll' not in entry.dll.decode().lower():
            continue
        for imp in entry.imports:
            name = by_ordinal.get(imp.ordinal, '?')
            if wanted and wanted not in name.lower():
                continue
            print('%-24s ordinal %-5d iat 0x%08x' % (name, imp.ordinal, imp.address))


if __name__ == '__main__':
    main()
