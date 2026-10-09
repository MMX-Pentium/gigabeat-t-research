"""Compile freestanding ARMv4 C, wrap ELF in CE PE, and check firmware imports."""
from pathlib import Path
import argparse, hashlib, json, struct, subprocess
import pefile

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
BASE = 0x10000

def align(x, n=4096): return (x+n-1)&-n

class ELF:
    def __init__(self, path):
        self.blob = path.read_bytes()
        b = self.blob
        if b[:7] != b'\x7fELF\x01\x01\x01': raise ValueError('Expected ELF32 little endian')
        h = struct.unpack_from('<HHIIIIIHHHHHH', b, 16)
        if h[1] != 40: raise ValueError('Expected ARM ELF')
        self.entry = h[3]
        off, size, count, strings = h[5], h[10], h[11], h[12]
        self.sections = [dict(zip(['nameoff','type','flags','addr','offset','size','link','info','align','entsize'],struct.unpack_from('<10I',b,off+i*size))) for i in range(count)]
        names = self.data(self.sections[strings])
        for s in self.sections: s['name'] = names[s['nameoff']:].split(b'\0')[0].decode()
    def data(self, s):
        return bytes(s['size']) if s['type']==8 else self.blob[s['offset']:s['offset']+s['size']]
    def symbols(self):
        result = {}
        for s in self.sections:
            if s['type'] != 2: continue
            names = self.data(self.sections[s['link']])
            for off in range(s['offset'],s['offset']+s['size'],16):
                n,v,z,info,other,index = struct.unpack_from('<IIIBBH',self.blob,off)
                result[names[n:].split(b'\0')[0].decode()] = (v,z,index)
        return result
    def absolute_relocations(self):
        result = set()
        for s in self.sections:
            if s['type'] != 9 or not self.sections[s['info']]['flags']&2: continue
            for off in range(s['offset'],s['offset']+s['size'],8):
                addr,info = struct.unpack_from('<II',self.blob,off)
                kind = info&255
                if kind in (2,38): result.add(addr-BASE) # R_ARM_ABS32 / TARGET1
                elif kind not in (0,3,28,29,42): raise ValueError(f'Unsupported ARM relocation {kind} at {addr:x}')
        return sorted(result)

def pe_image(elf, apis, ordinal_map):
    alloc = [s for s in elf.sections if s['flags']&2 and s['size']]
    imports_rva = align(max(s['addr']-BASE+s['size'] for s in alloc))
    imports = bytearray(40)
    dll = imports_rva+len(imports); imports.extend(b'coredll.dll\0')
    imports.extend(bytes((-len(imports))%4))
    ilt = imports_rva+len(imports)
    thunks = b''.join(struct.pack('<I',0x80000000|ordinal_map[n]) for n in apis)+bytes(4)
    imports.extend(thunks); iat = imports_rva+len(imports); imports.extend(thunks)
    struct.pack_into('<5I',imports,0,ilt,0,0,dll,iat)
    # Linker reserved IAT slots are replaced by the same ordinal thunks in their own section.
    iat_section = next(s for s in alloc if s['name']=='.iat')
    if iat_section['size'] != len(apis)*4: raise ValueError('IAT size mismatch')
    iat = iat_section['addr']-BASE
    struct.pack_into('<I',imports,16,iat)
    blocks = bytearray()
    grouped = {}
    for rva in elf.absolute_relocations(): grouped.setdefault(rva&~4095,[]).append(0x3000|(rva&4095))
    for page, entries in sorted(grouped.items()):
        if len(entries)%2: entries.append(0)
        blocks.extend(struct.pack('<II',page,8+2*len(entries))+struct.pack('<'+'H'*len(entries),*entries))
    reloc_rva = align(imports_rva+len(imports))
    sections = []
    for s in alloc:
        flags = 0x40000040
        if s['flags']&4: flags = 0x60000020
        if s['flags']&1: flags |= 0x80000000
        data = thunks[:-4] if s['name']=='.iat' else elf.data(s)
        sections.append((s['name'].encode(),s['addr']-BASE,data,flags))
    sections += [(b'.idata',imports_rva,bytes(imports),0xc0000040),(b'.reloc',reloc_rva,bytes(blocks),0x42000040)]
    headers_size = align(0x178+40*len(sections),512)
    headers = bytearray(headers_size); headers[:2] = b'MZ'
    struct.pack_into('<I',headers,0x3c,0x80); headers[0x80:0x84]=b'PE\0\0'
    struct.pack_into('<HHIIIHH',headers,0x84,0x1c0,len(sections),0,0,0,224,0x102)
    opt=0x98
    struct.pack_into('<HBBIIIIII',headers,opt,0x10b,6,1,sum(align(len(d),512) for n,r,d,f in sections if f&0x20),sum(align(len(d),512) for n,r,d,f in sections if not f&0x20),0,elf.entry-BASE,0x1000,0x2000)
    struct.pack_into('<IIIHHHHHHIIIIHHIIIIII',headers,opt+28,BASE,4096,512,4,0,0,0,5,0,0,align(reloc_rva+len(blocks)),headers_size,0,9,0,0x20000,0x1000,0x100000,0x1000,0,16)
    struct.pack_into('<II',headers,opt+96+8,imports_rva,40)
    struct.pack_into('<II',headers,opt+96+5*8,reloc_rva,len(blocks))
    struct.pack_into('<II',headers,opt+96+12*8,iat,len(apis)*4)
    result=bytearray(headers)
    for i,(n,r,d,f) in enumerate(sections):
        raw=len(result)
        struct.pack_into('<8sIIIIIIHHI',result,opt+224+i*40,n,len(d),r,align(len(d),512),raw,0,0,0,0,f)
        result.extend(d); result.extend(bytes((-len(result))%512))
    return bytes(result)

def main():
    p=argparse.ArgumentParser(); p.add_argument('--llvm',type=Path,default=ROOT/'tools/toolchain/clang+llvm-23.1.3-x86_64-pc-windows-msvc/bin'); p.add_argument('--firmware',type=Path,help='Extracted target ROM directory containing coredll.dll'); p.add_argument('--connect',action='store_true',help='Build WiFiConnect instead of WiFiHold'); a=p.parse_args()
    stem='connect' if a.connect else 'wifi'
    executable='WiFiConnect.exe' if a.connect else 'WiFiHold.exe'
    out=HERE/'generated'; out.mkdir(exist_ok=True)
    firmware=a.firmware or (ROOT/'MET802_firmware/generated/nkbin_dump' if a.connect else ROOT/'gbt_update_1_2_us/FW/nkbin_dump')
    exports=pefile.PE(str(firmware/'coredll.dll'))
    ordinal_map={s.name.decode():s.ordinal for s in exports.DIRECTORY_ENTRY_EXPORT.symbols if s.name}
    import re
    header=(HERE/'ce_abi.h').read_text(encoding='utf-8')
    if a.connect: header += (HERE/'connect_abi.h').read_text(encoding='utf-8')
    apis=re.findall(r'extern\s+[^;\n]*?\b(\w+)\s*\(',header)
    apis=list(dict.fromkeys(apis))
    missing=[n for n in apis if n not in ordinal_map]
    if missing: raise ValueError(f'Not exported by firmware: {missing}')
    dynamic_exports={}
    if a.connect:
        source=(HERE/'connect.c').read_text(encoding='utf-8')
        for handle,dll in [('library','WLANLib.dll'),('dbLibrary','WiFiCommon.dll')]:
            required=re.findall(r'resolve\('+handle+r',L"([^"]+)"',source)
            module=pefile.PE(str(firmware/dll))
            actual={symbol.name.decode() for symbol in module.DIRECTORY_ENTRY_EXPORT.symbols if symbol.name}
            missing=[name for name in required if name not in actual]
            if missing: raise ValueError(f'{dll} missing target exports: {missing}')
            dynamic_exports[dll]={'sha256':hashlib.sha256((firmware/dll).read_bytes()).hexdigest(),'names':required}
            if dll=='WLANLib.dll':
                symbols={symbol.name.decode():symbol for symbol in module.DIRECTORY_ENTRY_EXPORT.symbols if symbol.name}
                connect_name='?WLAN_Connect@@YAHPBGW4_NDIS_802_11_NETWORK_INFRASTRUCTURE@@W4_NDIS_802_11_AUTHENTICATION_MODE@@W4_NDIS_802_11_WEP_STATUS@@K0KK00@Z'
                if connect_name not in symbols: raise ValueError('MET802 ten-argument Connect export missing')
                power_name='?WLAN_PowerOn@@YAHXZ'
                required.append(connect_name)
                target=symbols[connect_name]; anchor=symbols[power_name]; cancel=symbols['?WLAN_ConnectCancel@@YAHXZ']
                if (target.ordinal,anchor.ordinal,cancel.ordinal)!=(7,36,8): raise ValueError('Unsupported MET802 ordinal layout')
                prologue=module.get_data(target.address,32)
                if prologue.hex()!='f0402de9dcd04de20370a0e10260a0e10150a0e10040a0e10030a0e34020a0e3': raise ValueError('Unsupported MET802 Connect prologue')
                relocations=[entry.rva for block in getattr(module,'DIRECTORY_ENTRY_BASERELOC',[]) for entry in block.entries if entry.type]
                if any(target.address<=rva<target.address+32 for rva in relocations): raise ValueError('Connect fingerprint contains relocation')
                (out/'connect_target.h').write_text(
                    '/* Generated from local MET802 WLANLib.dll; no firmware upload. */\n'
                    +'#define CONNECT_TARGET_NAME L"'+connect_name+'"\n'
                    +f'#define CONNECT_TARGET_ORDINAL {target.ordinal}\n#define CONNECT_ANCHOR_ORDINAL {anchor.ordinal}\n'
                    +f'#define CONNECT_CANCEL_ORDINAL {cancel.ordinal}\n'
                    +f'#define CONNECT_ANCHOR_DELTA {anchor.address-target.address}UL\n'
                    +'static const unsigned char connectTargetPrologue[32]={'+','.join(hex(x) for x in prologue)+'};\n',encoding='utf-8')
                dynamic_exports[dll]['connect_fallback']={'name':connect_name,'ordinal':target.ordinal,'anchor_ordinal':anchor.ordinal,'cancel_ordinal':cancel.ordinal,'anchor_delta':anchor.address-target.address,'prologue':prologue.hex()}

    assembly=['.syntax unified','.arm','.section .text.api,"ax",%progbits']
    assembly += ['.global __aeabi_memclr4','__aeabi_memclr4:','cmp r1, #0','bxeq lr','mov r2, #0','1:','strb r2, [r0], #1','subs r1, r1, #1','bne 1b','bx lr',
                 '.global __aeabi_memcpy4','__aeabi_memcpy4:','cmp r2, #0','bxeq lr','2:','ldrb r3, [r1], #1','strb r3, [r0], #1','subs r2, r2, #1','bne 2b','bx lr']
    for n in apis:
        assembly += [f'.global {n}',f'{n}:',f'ldr ip, .L_{n}','ldr ip, [ip]','bx ip',f'.L_{n}:',f'.word __iat_{n}']
    assembly += ['.section .iat,"aw",%progbits']
    for n in apis: assembly += [f'.global __iat_{n}',f'__iat_{n}:','.word 0']
    (out/'imports.s').write_text('\n'.join(assembly)+'\n')
    linker='ENTRY(entry)\nSECTIONS { . = 0x11000; .text : { *(.text*) } . = ALIGN(4096); .rdata : { *(.rodata*) } . = ALIGN(4096); .data : { *(.data*) *(.bss*) *(COMMON) } . = ALIGN(4096); .iat : { *(.iat) } /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment*) *(.note*) } }'
    (out/'layout.ld').write_text(linker)
    compiler=a.llvm/'clang.exe'; linker_exe=a.llvm/'ld.lld.exe'
    common=[str(compiler),'--target=armv4t-none-eabi','-march=armv4t','-marm','-mfloat-abi=soft','-Os','-ffreestanding','-fshort-wchar','-fno-builtin','-fno-stack-protector','-fno-unwind-tables','-fno-asynchronous-unwind-tables','-Wall','-Wextra','-Werror','-c']
    for source in [HERE/(stem+'.c'),out/'imports.s']:
        flags=common if source.suffix=='.c' else [str(compiler),'--target=armv4t-none-eabi','-march=armv4t','-marm','-c']
        subprocess.run(flags+[str(source),'-o',str(out/(source.stem+'.o'))],check=True)
    subprocess.run([str(linker_exe),'-T',str(out/'layout.ld'),'--emit-relocs',str(out/(stem+'.o')),str(out/'imports.o'),'-o',str(out/(stem+'.elf'))],check=True)
    elf=ELF(out/(stem+'.elf')); image=pe_image(elf,apis,ordinal_map)
    dest=out/executable; dest.write_bytes(image)
    pe=pefile.PE(data=image)
    if pe.OPTIONAL_HEADER.Subsystem!=9 or pe.FILE_HEADER.Machine!=0x1c0: raise ValueError('CE header mismatch')
    if len(pe.DIRECTORY_ENTRY_IMPORT[0].imports)!=len(apis): raise ValueError('Import mismatch')
    report={'firmware_source':str(firmware.relative_to(ROOT)) if firmware.is_relative_to(ROOT) else str(firmware),'coredll_sha256':hashlib.sha256((firmware/'coredll.dll').read_bytes()).hexdigest(),'sha256':hashlib.sha256(image).hexdigest(),'bytes':len(image),'machine':'0x1c0','subsystem':9,'entry_rva':hex(elf.entry-BASE),'imports':{n:ordinal_map[n] for n in apis},'dynamic_exports':dynamic_exports,'base_relocations':len(elf.absolute_relocations()),'runtime_verified':False}
    (out/('connect-build-report.json' if a.connect else 'build-report.json')).write_text(json.dumps(report,indent=2))
    print(json.dumps(report,indent=2))

if __name__=='__main__': main()
