"""Read-only extraction of WLAN exports, disassembly and CE FDF settings."""
from pathlib import Path
import json, struct
import pefile, capstone

ROOT = Path(__file__).resolve().parents[2]
ROM = ROOT / 'gbt_update_1_2_us/FW/nkbin_dump'
OUT = Path(__file__).resolve().parent

def fdf_records(blob):
    """FDF record length excludes first 4 bytes; lengths are UTF-16 units."""
    pos, key = 8, None
    while pos < len(blob):
        size, kind = struct.unpack_from('<HH', blob, pos)
        end = pos + size + 4
        if end > len(blob) or size < 4:
            raise ValueError(f'Invalid FDF record at {pos:#x}')
        if kind == 1:
            hive, count = struct.unpack_from('<HH', blob, pos + 4)
            key = (hive, blob[pos+8:pos+8+count*2].decode('utf-16le').rstrip('\0'))
            yield dict(offset=pos, kind='key', hive=hive, key=key[1])
        elif kind == 2:
            typ, count, nbytes = struct.unpack_from('<HHH', blob, pos + 4)
            name = blob[pos+10:pos+10+count*2].decode('utf-16le').rstrip('\0')
            data = blob[pos+10+count*2:pos+10+count*2+nbytes]
            value = (struct.unpack('<I', data)[0] if typ == 4 and len(data)==4 else
                     data.decode('utf-16le').rstrip('\0') if typ in (1,7) else data.hex())
            yield dict(offset=pos, kind='value', hive=key[0], key=key[1], name=name,
                       type=typ, value=value)
        else:
            raise ValueError(f'Unknown record kind {kind} at {pos:#x}')
        pos = end

def main():
    decoder = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
    for name in ('WLANLib.dll', 'sdhc.dll'):
        pe = pefile.PE(str(ROM/name))
        base = pe.OPTIONAL_HEADER.ImageBase
        exports = [dict(ordinal=x.ordinal, address=hex(base+x.address),
                        name=(x.name or b'').decode()) for x in pe.DIRECTORY_ENTRY_EXPORT.symbols]
        (OUT/(name+'.exports.json')).write_text(json.dumps(exports,indent=2),encoding='utf-8')
        lines = []
        for section in pe.sections:
            if not section.Characteristics & 0x20000000: continue
            data = section.get_data()
            for pos in range(0,len(data)-3,4):
                for ins in decoder.disasm(data[pos:pos+4],base+section.VirtualAddress+pos):
                    lines.append(f'{ins.address:08x} {ins.mnemonic} {ins.op_str}')
        (OUT/(name+'.asm')).write_text('\n'.join(lines),encoding='utf-8')
    records = list(fdf_records((ROM/'default.fdf').read_bytes()))
    selected = [r for r in records if ('KS7010' in r['key'] or
                'SDHC_ARM11' in r['key'] or '\\Control\\Power' in r['key'])]
    (OUT/'driver-registry.json').write_text(json.dumps(selected,indent=2,ensure_ascii=False),encoding='utf-8')
    print(f'Parsed {len(records)} FDF records; selected {len(selected)} driver/power records')

if __name__ == '__main__': main()
