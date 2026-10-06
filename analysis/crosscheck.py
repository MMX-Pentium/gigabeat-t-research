import json,struct,pathlib,pefile
p=pefile.PE('gbt_update_1_2_us/FW/pmcboot_dump/nk.exe');d=p.__data__
for va in [0x88069ca0,0x8805fcac,0x88061164,0x88069f38,0x88065a10]:
 off=p.get_offset_from_rva(va-p.OPTIONAL_HEADER.ImageBase);raw=va-0x08040000
 b=pathlib.Path('gbt_update_1_2_us/FW/pmcboot_secure.bin').read_bytes();rs=json.loads(pathlib.Path('analysis/pmcboot_secure_records.json').read_text())['records']
 found=[r for r in rs if not r.get('terminal') and r['address']<=raw<r['address']+r['length']]
 print(hex(va),'PEoff',hex(off),'bytes',d[off:off+16].hex(),'BIN',[(hex(r['offset']+12+raw-r['address']),b[r['offset']+12+raw-r['address']:r['offset']+28+raw-r['address']].hex()) for r in found])
