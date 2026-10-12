"""Build a coredll-only WinCE 5 ARM file server using the local MET802 dump."""
from pathlib import Path
import importlib.util, re, subprocess, hashlib, json
import pefile
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
spec=importlib.util.spec_from_file_location('ce_build',ROOT/'tools/ce-wifi/build.py')
ce=importlib.util.module_from_spec(spec); spec.loader.exec_module(ce)
def main():
    out=HERE/'generated'; out.mkdir(exist_ok=True)
    page=(HERE/'index.html').read_bytes()
    (out/'page.h').write_text('static const char page[]={'+','.join(str(x) for x in page)+',0};')
    firmware=ROOT/'MET802_firmware/generated/nkbin_dump'
    dll=pefile.PE(str(firmware/'coredll.dll'))
    ordinals={s.name.decode():s.ordinal for s in dll.DIRECTORY_ENTRY_EXPORT.symbols if s.name}
    apis=list(dict.fromkeys(re.findall(r'extern\s+[^;\n]*?\b(\w+)\s*\(', (HERE/'ce_abi.h').read_text())))
    assert not [n for n in apis if n not in ordinals], 'Missing native import'
    asm=['.syntax unified','.arm','.section .text.api,"ax",%progbits']
    asm += ['.global __aeabi_memclr4','__aeabi_memclr4:','cmp r1, #0','bxeq lr','mov r2, #0','1:','strb r2, [r0], #1','subs r1, r1, #1','bne 1b','bx lr','.global __aeabi_memcpy4','__aeabi_memcpy4:','cmp r2, #0','bxeq lr','2:','ldrb r3, [r1], #1','strb r3, [r0], #1','subs r2, r2, #1','bne 2b','bx lr']
    for n in apis: asm += [f'.global {n}',f'{n}:',f'ldr ip, .L_{n}','ldr ip, [ip]','bx ip',f'.L_{n}:',f'.word __iat_{n}']
    asm += ['.section .iat,"aw",%progbits']
    for n in apis: asm += [f'.global __iat_{n}',f'__iat_{n}:','.word 0']
    (out/'imports.s').write_text('\n'.join(asm)+'\n')
    (out/'layout.ld').write_text('ENTRY(entry)\nSECTIONS { . = 0x11000; .text : { *(.text*) } . = ALIGN(4096); .rdata : { *(.rodata*) } . = ALIGN(4096); .data : { *(.data*) *(.bss*) *(COMMON) } . = ALIGN(4096); .iat : { *(.iat) } /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment*) *(.note*) } }')
    llvm=ROOT/'tools/toolchain/clang+llvm-23.1.3-x86_64-pc-windows-msvc/bin'
    flags=['--target=armv4t-none-eabi','-march=armv4t','-marm','-mfloat-abi=soft','-Os','-ffreestanding','-fshort-wchar','-fno-builtin','-fno-stack-protector','-fno-unwind-tables','-fno-asynchronous-unwind-tables','-Wall','-Wextra','-Werror','-c']
    for src in [HERE/'webfiles.c',out/'imports.s']:
        options=flags if src.suffix=='.c' else ['--target=armv4t-none-eabi','-march=armv4t','-marm','-c']
        subprocess.run([str(llvm/'clang.exe')]+options+[str(src),'-o',str(out/(src.stem+'.o'))],check=True)
    subprocess.run([str(llvm/'ld.lld.exe'),'-T',str(out/'layout.ld'),'--emit-relocs',str(out/'webfiles.o'),str(out/'imports.o'),'-o',str(out/'webfiles.elf')],check=True)
    elf=ce.ELF(out/'webfiles.elf'); data=ce.pe_image(elf,apis,ordinals)
    (out/'WebFiles.exe').write_bytes(data)
    report={'bytes':len(data),'sha256':hashlib.sha256(data).hexdigest(),'imports':{n:ordinals[n] for n in apis},'runtime_verified':False}
    (out/'build-report.json').write_text(json.dumps(report,indent=2)); print(json.dumps(report,indent=2))
if __name__=='__main__': main()
