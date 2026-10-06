import pathlib,struct,json
for name in ['NK','Recovery','pmcboot_secure']:
 d=pathlib.Path('gbt_update_1_2_us/FW/'+name+'.bin').read_bytes(); j=json.loads(pathlib.Path('analysis/'+name+'_records.json').read_text());base=j['start'];mem=bytearray(j['size'])
 for r in j['records']:
  if not r.get('terminal'):mem[r['address']-base:r['address']-base+r['length']]=d[r['offset']+12:r['offset']+12+r['length']]
 magic,toc=struct.unpack_from('<II',mem,0x40); reloc={'NK':0,'Recovery':0x080a8000,'pmcboot_secure':0x08040000}[name]; off=toc-reloc-base; hdr=struct.unpack_from('<17I2H3I',mem,off); ext=hdr[-3]-reloc if hdr[-3] else 0
 print(name,'magic',hex(magic),'TOC',hex(toc),'CPU',hex(hdr[17]),'RAM',*[hex(x) for x in hdr[5:8]],'extensions',hex(ext))
 count=0
 while ext and base<=ext<base+len(mem) and count<10:
  # ROMPID extension: name[24], type, pdata, length, reserved, next
  x=mem[ext-base:ext-base+44];nm=x[:24].split(b'\x00')[0];vals=struct.unpack_from('<5I',x,24)
  print('extension',hex(ext),nm,[hex(v) for v in vals]);ext=vals[-1]-reloc if vals[-1] else 0;count+=1
 pathlib.Path('analysis/'+name+'_romhdr.json').write_text(json.dumps({'magic':hex(magic),'toc':hex(toc),'fields':[hex(x) for x in hdr]},indent=2))
