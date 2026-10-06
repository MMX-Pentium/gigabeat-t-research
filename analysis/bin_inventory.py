import pathlib,struct,hashlib,re,json
root=pathlib.Path('gbt_update_1_2_us')
out=pathlib.Path('analysis')
for p in list((root/'FW').glob('*.bin')):
 d=p.read_bytes(); print(p.name,len(d),d[:32].hex(),hashlib.sha256(d).hexdigest())
 if d[:7]==b'B000FF\n':
  start,size=struct.unpack_from('<II',d,7); pos=15; records=[]
  while pos+12<=len(d):
   a,n,c=struct.unpack_from('<III',d,pos); off=pos;pos+=12
   if a==0: records.append({'offset':off,'address':a,'length':n,'checksum':c,'terminal':True});break
   b=d[pos:pos+n]; records.append({'offset':off,'address':a,'length':n,'checksum':c,'actual_sum':sum(b)&0xffffffff});pos+=n
  (out/(p.stem+'_records.json')).write_text(json.dumps({'start':start,'size':size,'end':pos,'trailing':len(d)-pos,'records':records},indent=2))
  print('header',hex(start),hex(size),'records',len(records),'end',pos,'trailing',len(d)-pos,'checksum mismatches',sum(r.get('actual_sum',r['checksum'])!=r['checksum'] for r in records))
  print(records[:3],records[-3:])
for p in [root/'T2Update.exe',root/'FW/pmcboot_secure.bin',root/'FW/pmcboot_dump/nk.exe',root/'FW/Rec_dump/pmcrecover.exe',root/'FW/nkbin_dump/tsbFRUP.exe']:
 d=p.read_bytes(); lines=[]
 for enc,pat in [('ascii',rb'[\x20-\x7e]{5,}'),('utf16',rb'(?:[\x20-\x7e]\x00){5,}')]:
  for m in re.finditer(pat,d): lines.append(f'{m.start():08x} {enc} '+m.group().decode('ascii' if enc=='ascii' else 'utf-16le'))
 (out/(p.parent.name+'_'+p.name+'_strings.txt')).write_text('\n'.join(lines),encoding='utf-8')
