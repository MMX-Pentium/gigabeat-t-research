import pathlib,pefile,capstone
p=pefile.PE('gbt_update_1_2_us/FW/pmcboot_dump/nk.exe');base=p.OPTIONAL_HEADER.ImageBase;md=capstone.Cs(capstone.CS_ARCH_ARM,capstone.CS_MODE_ARM)
with open('analysis/boot_disasm.txt','w') as f:
 for s in p.sections:
  if s.Characteristics&0x20000000:
   data=s.get_data()
   for k in range(0,len(data)-3,4):
    for i in md.disasm(data[k:k+4],base+s.VirtualAddress+k):f.write(f'{i.address:08x} {i.bytes.hex()} {i.mnemonic} {i.op_str}\n')
