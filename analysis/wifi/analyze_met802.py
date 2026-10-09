"""Extract an authorized local MET802 dump and compare public WLAN ABI.

Generated firmware bytes stay below the git-ignored generated directory.
The external extractor must already be installed with user permission.
"""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess
import sys
import pefile
import capstone

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'MET802_firmware/generated'
ROM = OUT / 'nkbin_dump'
OLD = ROOT / 'gbt_update_1_2_us/FW/nkbin_dump'


def main():
    extractor = ROOT / 'tools/toolchain/extract-wince-rom/extract_wince_rom.py'
    if not extractor.exists():
        raise SystemExit('Install the user-authorized extractor before running.')
    subprocess.run([sys.executable, str(extractor),
                    str(ROOT / 'MET802_firmware/NK.bin'), '-o',
                    str(OUT / 'rom-extract'), '--fs=raw', '--sections=no'], check=True)
    shutil.copytree(OUT / 'rom-extract/fs/Windows', ROM, dirs_exist_ok=True)
    report = {'dump_sha256': hashlib.sha256((ROOT / 'MET802_firmware/NK.bin').read_bytes()).hexdigest(),
              'modules': {}}
    decoder = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
    for name in ['coredll.dll', 'WLANLib.dll', 'WiFiCommon.dll', 'sdhc.dll', 'ks7010sd.dll']:
        pe = pefile.PE(str(ROM / name))
        old = pefile.PE(str(OLD / name))
        def exports(image):
            return {s.name.decode(): {'ordinal': s.ordinal, 'rva': hex(s.address)}
                    for s in image.DIRECTORY_ENTRY_EXPORT.symbols if s.name}
        new_exports, old_exports = exports(pe), exports(old)
        report['modules'][name] = {'image_base': hex(pe.OPTIONAL_HEADER.ImageBase),
            'exports': new_exports, 'added_names': sorted(new_exports.keys() - old_exports.keys()),
            'removed_names': sorted(old_exports.keys() - new_exports.keys()),
            'changed_ordinals': {n: [old_exports[n]['ordinal'], new_exports[n]['ordinal']]
                for n in old_exports.keys() & new_exports.keys()
                if old_exports[n]['ordinal'] != new_exports[n]['ordinal']}}
        lines = []
        for section in pe.sections:
            if not section.Characteristics & 0x20000000:
                continue
            blob = section.get_data()
            for off in range(0, len(blob) - 3, 4):
                for ins in decoder.disasm(blob[off:off+4], pe.OPTIONAL_HEADER.ImageBase + section.VirtualAddress + off):
                    lines.append(f'{ins.address:08x} {ins.mnemonic} {ins.op_str}')
        (OUT / (name + '.asm')).write_text('\n'.join(lines), encoding='utf-8')
    (OUT / 'wlan-abi-comparison.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print('Local firmware extraction and WLAN ABI comparison complete:', ROM)


if __name__ == '__main__':
    main()
