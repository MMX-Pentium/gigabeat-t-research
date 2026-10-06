import pefile,struct
p=pefile.PE('gbt_update_1_2_us/FW/pmcboot_dump/nk.exe');b=p.OPTIONAL_HEADER.ImageBase;d=p.__data__
for target in [0x8805fc2c,0x88061164,0x880953a8,0x880953b4,0x880953b8]:
 print('pointer',hex(target),[hex(b+p.get_rva_from_offset(i)) for i in range(0,len(d)-4,4) if d[i:i+4]==struct.pack('<I',target)])
