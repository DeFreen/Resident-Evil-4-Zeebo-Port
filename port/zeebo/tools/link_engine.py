"""Strict ARM/BREW link audit for the recovered engine. No missing-symbol stubs.
The installable MOD/MIF is still built in the user's VMware environment.
"""
from pathlib import Path
import importlib.util,json,shlex,subprocess,sys
import check_engine as engine
from resident_groups import normalize
HERE=engine.HERE
REPO=engine.REPO
OUT=HERE/'generated/engine-link'
BIN=Path(r'C:/Program Files (x86)/GNU Tools ARM Embedded/4.9 2015q3/bin')

def run(args,**kwargs):
    args=[str(x) for x in args]
    if sum(len(x)+3 for x in args)>16000:
        response=OUT/'tool-input.rsp'
        response.write_text('\n'.join(json.dumps(x.replace('\\','/')) for x in args[1:]))
        args=[args[0],'@'+str(response)]
    r=subprocess.run(args,capture_output=True,text=True,**kwargs)
    if r.returncode:raise RuntimeError(r.stdout+r.stderr)
    return r

def main():
    OUT.mkdir(parents=True,exist_ok=True)
    spec=importlib.util.spec_from_file_location('three_ds_recipe',REPO/'port/3ds/build.py')
    old=importlib.util.module_from_spec(spec);spec.loader.exec_module(old)
    def legacy_run(args,cwd=None,quiet=False):
        names={'llvm-nm':'arm-none-eabi-nm.exe','llvm-cxxfilt':'arm-none-eabi-c++filt.exe'}
        command=[str(BIN/names[args[0]]) if args[0] in names else args[0]]+args[1:]
        return subprocess.run(command,cwd=cwd,capture_output=True,text=True)
    old.run=legacy_run
    # aliases_for invokes c++filt directly; use the same GNU toolchain as the VM.
    def demangle(names):
        names=list(names)
        r=run([BIN/'arm-none-eabi-c++filt.exe'],input='\n'.join(names))
        return dict(zip(names,r.stdout.splitlines()))
    old.demangle=demangle
    rows=json.loads((engine.OUT/'report.json').read_text())['results']
    if any(not r['ok'] for r in rows):raise RuntimeError('Compile failures remain in engine-check/report.json')
    records=[]
    for line in (engine.audit_source.RECORD/'log.txt').read_text().splitlines():
        cwd,tool,args=line.split('\t',2);records.append((cwd,tool,shlex.split(args)))
    def obj(dc):
        rel=dc.split('/obj/',1)[-1]
        return engine.OUT/'obj'/rel
    keeps={a[-1]:([old.strip_us(a[i+1]) for i,x in enumerate(a) if x=='-G'],[a[i+1] for i,x in enumerate(a) if x=='--redefine-sym']) for _,tool,a in records if tool=='sh-elf-objcopy' and '-G' in a}
    modules={}
    for _,tool,a in records:
        if tool!='sh-elf-ld' or '-r' not in a or '-T' not in a or not a[a.index('-o')+1].endswith('.o.tmp'):continue
        dc_out=a[a.index('-o')+1][:-4];name=Path(dc_out).stem
        state=engine.audit_source.mapped(a[a.index('-T')+1]);script=OUT/(name+'.state.ld')
        old.module_state_ld(str(state),str(script),name)
        inputs=[obj(x) for x in a if x.endswith('.o')]
        tmp=OUT/(name+'.partial.o');final=OUT/(name+'.o')
        run([BIN/'arm-none-eabi-ld.exe','-r','-d','-T',script,'-o',tmp]+inputs)
        normalize(tmp)
        defined,undefined=old.nm_lists(str(tmp));alias=OUT/(name+'.aliases.ld')
        lines,remaining=old.aliases_for(undefined,defined,str(alias))
        if lines:
            other=OUT/(name+'.aliases.o');run([BIN/'arm-none-eabi-ld.exe','-r','-d','-o',other,tmp,alias]);tmp=other
        keep,redefine=keeps.get(dc_out,([],[]));command=[BIN/'arm-none-eabi-objcopy.exe']
        for symbol in keep:command+=['-G',symbol]
        for pair in redefine:
            left,right=pair.split('=');command+=['--redefine-sym',old.strip_us(left)+'='+old.strip_us(right)]
        run(command+[tmp,final]);modules[dc_out]=final
    inputs=[];wrap=[]
    for cwd,tool,a in records:
        if tool!='sh-elf-g++' or '-c' in a or '-o' not in a or not a[a.index('-o')+1].endswith('re4dc-game.elf'):continue
        for x in a:
            if x.startswith('-Wl,--wrap='):wrap.append(x)
            if not x.endswith('.o') or 'coarse_skin_sh4' in x or x.endswith('obj/missing.o') or '/kosfix/' in x or '_sh4.o' in x:continue
            dc=x if x.startswith('/') else engine.posixpath.normpath(engine.posixpath.join(cwd,x))
            if dc.endswith('/platform/sh4zam_direct.o'):continue # re4_zam.c is linked by the BREW platform
            inputs.append(modules.get(dc,obj(dc)))
    if not inputs:raise RuntimeError('No recorded game link was found')
    if any(not x.exists() for x in inputs):raise RuntimeError('Missing link inputs: '+str([str(x) for x in inputs if not x.exists()]))
    game_main=OUT/'game_main.o'
    src_main=engine.OUT/'obj/src/game/main.o'
    run([BIN/'arm-none-eabi-objcopy.exe','--redefine-sym','main=re4dc_game_main',src_main,game_main])
    inputs=[game_main if x==src_main else x for x in inputs]
    # Overlay table: exactly the structure consumed by platform/modules.cpp.
    names=[p.name.split('.state.ld')[0] for p in OUT.glob('*.state.ld') if 'linked resident' in p.read_text()]
    source='struct Module {const char *name;void (*prolog)();void (*epilog)();char *data,*data_end,*bss,*bss_end,*pristine;};\nextern "C" {\n'
    for n in names:source+=f'void {n}_prolog();void {n}_epilog();\n'+''.join(f'extern char re4dc_mod_{n}_{s}[];\n' for s in ('data','data_end','bss','bss_end','pristine'))
    source+='extern const Module k3ds_resident_modules[]={\n'
    for n in names:source+='{"'+n+'",'+n+'_prolog,'+n+'_epilog,'+','.join('re4dc_mod_'+n+'_'+s for s in ('data','data_end','bss','bss_end','pristine'))+'},\n'
    source+='{0,0,0,0,0,0,0,0}};\n}\n'
    (OUT/'resident_modules.cpp').write_text(source)
    run([BIN/'arm-none-eabi-g++.exe','-std=gnu++14','-O2','-mcpu=arm1136jf-s','-marm','-mfloat-abi=soft','-fshort-wchar','-ffunction-sections','-fdata-sections','-c',OUT/'resident_modules.cpp','-o',OUT/'resident_modules.o'])
    inputs.append(OUT/'resident_modules.o')
    defined=set();undefined=set()
    for p in inputs:
        d,u=old.nm_lists(str(p));defined|=d;undefined|=u
    old.aliases_for(undefined-defined,defined,str(OUT/'aliases.ld'))
    old.manual_aliases(str(OUT/'manual.ld'))
    host=HERE/'generated/arm-check'
    platform=[p for p in host.glob('*.o') if p.name!='fdlibm_layout_test.o']
    script=Path('D:/oot/Qualcomm/Brew MP SDK/Toolset 7.10 Rev 12.0.1549664/bin/elf2mod/src/gnu/elf2mod.x')
    command=[str(BIN/'arm-none-eabi-g++.exe'),'-nostartfiles','-Wl,--gc-sections','-Wl,--entry=AEEMod_Load','-Wl,--undefined=re4dc_game_main','-Wl,--emit-relocs','-Wl,--strip-debug','-Wl,--no-wchar-size-warning','-T',str(script),'-o',str(OUT/'re4_zeebo_engine.elf')]
    command+=['-Wl,--wrap='+n for n in ('malloc','calloc','realloc','free','_malloc_r','_calloc_r','_realloc_r','_free_r','memalign','_memalign_r')]+wrap
    command += [str(p) for p in platform+inputs]+[str(OUT/'aliases.ld'),str(OUT/'manual.ld'),'-lm']
    (OUT/'link-command.json').write_text(json.dumps(command,indent=2))
    response=OUT/'engine-link.rsp'
    response.write_text('\n'.join(json.dumps(x.replace('\\','/')) for x in command[1:]))
    result=subprocess.run([command[0],'@'+str(response)],capture_output=True,text=True)
    (OUT/'link.log').write_text(result.stdout+result.stderr)
    print('Strict engine link:',result.returncode,'modules:',len(modules),'inputs:',len(inputs))
    if result.returncode:print('\n'.join((result.stdout+result.stderr).splitlines()[:24]))
    return result.returncode
if __name__=='__main__':
    try:sys.exit(main())
    except Exception as e:print(e);sys.exit(1)
