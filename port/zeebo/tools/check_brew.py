#!/usr/bin/env python3
"""Compile/link the validation app with ARM GCC and installed BREW headers.
Writes only generated/arm-check; the installable VM build remains build_vm.cmd.
"""
import argparse
from pathlib import Path
import subprocess
HERE=Path(__file__).resolve().parent.parent
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--engine',action='store_true',help='Link the exported real engine archive; no missing-symbol stubs')
    p.add_argument('--gcc',type=Path,default=Path(r'C:\Program Files (x86)\GNU Tools ARM Embedded\4.9 2015q3\bin\arm-none-eabi-gcc.exe'))
    p.add_argument('--sdk',type=Path,default=Path('D:/oot/Qualcomm/Brew MP SDK/Platforms/BREW 4.0.2 SP19/sdk'))
    p.add_argument('--toolset',type=Path,default=Path('D:/oot/Qualcomm/Brew MP SDK/Toolset 7.10 Rev 12.0.1549664'))
    p.add_argument('--engine-archive',type=Path,help='Diagnostic archive override, never changes VM recipe')
    p.add_argument('--keep-symbol',action='append',default=[])
    p.add_argument('--link-only',action='store_true')
    p.add_argument('--image-base',type=lambda v:int(v,0),default=0)
    p.add_argument('--output',type=Path)
    args=p.parse_args();out=HERE/'generated/arm-check';out.mkdir(parents=True,exist_ok=True)
    sources=['AEEAppGen','AEEModGen','re4_brew','re4_input','re4_package','re4_fibers','re4_context','re4_memory','re4_kos','re4_fs','re4_validation','re4_engine','re4_gles','re4_math_aliases','re4_zam','zeebo_libc','vendor/miniz/miniz']
    flags=['-marm','-mcpu=arm1136jf-s','-mtune=arm1136jf-s','-mfloat-abi=soft','-fshort-wchar','-std=gnu99','-O2',
        '-D__ARMCGCC','-DRE4DC_ZEEBO=1','-fno-strict-aliasing','-fno-unwind-tables','-fno-asynchronous-unwind-tables',
        '-ffunction-sections','-fdata-sections','-fomit-frame-pointer']
    flags+=['-D'+s for s in ('MINIZ_NO_STDIO','MINIZ_NO_TIME','MINIZ_NO_ARCHIVE_APIS','MINIZ_NO_ZLIB_APIS')]
    if args.engine:flags+=['-DRE4DC_ENGINE_LINKED=1']
    includes=[HERE,HERE/'vendor/hid',HERE/'vendor/miniz',HERE/'include/override',HERE.parent/'3ds/include/override',HERE.parent/'3ds/include/kosinc',HERE.parent/'3ds/kos3ds/kos',HERE.parent.parent/'include',args.sdk/'inc',args.sdk.parent/'inc']
    flags+=['-I'+str(i) for i in includes]
    sources+=['re4_audio_stream','re4_pvr_prim','re4_pvr_texture','re4_pvr_palette','re4_pvr_fog']
    objects=[]
    for name in sources:
        obj=out/(Path(name).name+'.o');objects.append(str(obj))
        if not args.link_only:subprocess.run([str(args.gcc)]+flags+['-c',str(HERE/(name+'.c')),'-o',str(obj)],check=True)
        print('ARM/BREW OK '+name,flush=True)
    cxx=str(args.gcc).replace('gcc.exe','g++.exe')
    cppflags=[f for f in flags if not f.startswith('-std=')]+['-std=gnu++14','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics','-include',str(HERE/'include/re4dc_zeebo_pre.h')]
    for name in ('re4_ta_renderer','re4_pvr','re4_vblank','re4_platform','re4_system','re4_aica_mixer','re4_skin'):
        obj=out/(name+'.o');objects.append(str(obj))
        if not args.link_only:subprocess.run([cxx]+cppflags+['-c',str(HERE/(name+'.cpp')),'-o',str(obj)],check=True)
        print('ARM/BREW C++ OK '+name,flush=True)
    script=args.toolset/'bin/elf2mod/src/gnu/elf2mod.x'
    if args.image_base:
        relocated=out/'cpu-diagnostic.x'
        relocated.write_text(script.read_text().replace('. = 0x0;', '. = 0x%x;'%args.image_base,1))
        script=relocated
    link=['-nostartfiles','-Wl,--gc-sections','-Wl,--strip-debug','-Wl,--entry=AEEMod_Load','-Wl,--emit-relocs','-Wl,--no-wchar-size-warning','-T',str(script)]
    link+=['-Wl,--wrap='+name for name in ('malloc','calloc','realloc','free','_malloc_r','_calloc_r','_realloc_r','_free_r','memalign','_memalign_r')]
    # Keep the real scene path in the check ELF even before game main is
    # linked; otherwise section GC can conceal unresolved backend functions.
    link+=['-Wl,--undefined=pvr_init','-Wl,--undefined=pvr_scene_finish']
    elf=out/('re4_zeebo_complete.elf' if args.engine else 're4_zeebo_validation.elf')
    if args.output:elf=args.output
    if args.engine:
        import shlex
        rule=(HERE/'generated/engine-vm/link.mk').read_text()
        exported=next(line.split('+=',1)[1] for line in rule.splitlines() if line.startswith('LD_FLAGS +='))
        exported=shlex.split(exported.replace('$(space)',''))
        if args.engine_archive:
            exported=[str(args.engine_archive) if v.endswith('re4_engine.lib') else v for v in exported]
        link+=exported
    link+=['-Wl,--undefined='+name for name in args.keep_symbol]
    subprocess.run([cxx]+link+objects+['-lm','-o',str(elf)],cwd=HERE,check=True)
    subprocess.run([str(args.gcc.parent/'arm-none-eabi-size.exe'),str(elf)],check=True)
    print('Linked real RE4 engine ELF; ENGINE_LINKED=1.' if args.engine else 'Linked validation ELF only; ENGINE_LINKED=0.')
    print('Final installable MOD/MIF: build_vm.cmd inside VMware.')
if __name__=='__main__':main()
