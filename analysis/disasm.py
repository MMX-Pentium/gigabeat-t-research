import pefile,capstone,struct,pathlib
p=pathlib.Path('gbt_update_1_2_us/FW/pmcboot_dump/nk.exe');d=p.read_bytes(); pe=pefile.PE(data=d);base=pe.OPTIONAL_HEADER.ImageBase
print('base',hex(base),'entry',hex(base+pe.OPTIONAL_HEADER.AddressOfEntryPoint))
for s in pe.sections:print(s.Name,hex(s.VirtualAddress),hex(s.PointerToRawData),hex(s.SizeOfRawData))
md=capstone.Cs(capstone.CS_ARCH_ARM,capstone.CS_MODE_ARM);md.detail=True
lines=[]
for s in pe.sections:
 if s.Characteristics&0x20000000:
  for i in md.disasm(s.get_data(),base+s.VirtualAddress): lines.append(f'{i.address:08x} {i.bytes.hex()} {i.mnemonic} {i.op_str}')
pathlib.Path('analysis/boot_disasm.txt').write_text('\n'.join(lines))
for off in [0x6680,0xa1b8,0xa1fc,0xa294,0xa2d0,0xa320,0x9e40]:
 va=base+pe.get_rva_from_offset(off);print('STRING',hex(off),hex(va),'PTRS',[hex(base+pe.get_rva_from_offset(x)) for x in range(0,len(d)-4,4) if d[x:x+4]==struct.pack('<I',va)])
