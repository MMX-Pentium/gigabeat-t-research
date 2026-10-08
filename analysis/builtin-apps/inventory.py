import pathlib,re,json,pefile
root=pathlib.Path('gbt_update_1_2_us/FW')
exports={}
for f in (root/'nkbin_dump').glob('*.dll'):
 try:
  pe=pefile.PE(str(f));exports[f.name.lower()]={x.ordinal:x.name.decode(errors='replace') if x.name else str(x.ordinal) for x in pe.DIRECTORY_ENTRY_EXPORT.symbols}
 except Exception:pass
out=[]
for folder in ['nkbin_dump','Rec_dump']:
 for f in (root/folder).glob('*.exe'):
  pe=pefile.PE(str(f));b=f.read_bytes();strings=[]
  for pat,enc in [(rb'[\x20-\x7e]{5,}','ascii'),(rb'(?:[\x20-\x7e]\x00){5,}','utf-16le')]:
   for m in re.finditer(pat,b):strings.append({'offset':hex(m.start()),'text':m.group().decode(enc)})
  imports={}
  for d in getattr(pe,'DIRECTORY_ENTRY_IMPORT',[]):
   dll=d.dll.decode(); imports[dll]=[x.name.decode() if x.name else exports.get(dll.lower(),{}).get(x.ordinal,'ordinal'+str(x.ordinal)) for x in d.imports]
  out.append({'file':str(f),'size':len(b),'image_base':hex(pe.OPTIONAL_HEADER.ImageBase),'entrypoint':hex(pe.OPTIONAL_HEADER.ImageBase+pe.OPTIONAL_HEADER.AddressOfEntryPoint),'imports':imports,'strings':strings})
pathlib.Path('analysis/builtin-apps/inventory.json').write_text(json.dumps(out,ensure_ascii=False,indent=2),encoding='utf-8')
for x in out:
 print('\n'+x['file']);print(json.dumps(x['imports'],ensure_ascii=False));print('\n'.join(s['text'] for s in x['strings'] if len(s['text'])>7 and not s['text'].startswith('????')))
