"""Export the verified engine inputs to a make recipe for the Windows VMware.
No compiler or Python installation is needed in the VM beyond the existing ARM GCC.
"""
from pathlib import Path
import hashlib,json,shlex,shutil
import check_engine as engine
HERE=engine.HERE
OUT=HERE/'generated/engine-vm'
LINK=HERE/'generated/engine-link'

def relative(p):return Path(p).relative_to(HERE).as_posix()
def quote(s):return json.dumps(str(s).replace('\\','/'))
def write(p,text):
    p.parent.mkdir(parents=True,exist_ok=True)
    if not p.exists() or p.read_text()!=text:p.write_text(text,encoding='utf-8',newline='\n')
def main():
    report=json.loads((engine.OUT/'report.json').read_text())
    if report['failed']:raise RuntimeError('The ARM compile report still has failed objects')
    rows=report['results']
    if any('vm_source' not in r or not Path(r['vm_source']).is_file() for r in rows):raise RuntimeError('Run the complete check_engine.py once to prepare VM inputs')
    OUT.mkdir(parents=True,exist_ok=True)
    lines=['# Generated for the user\'s Windows VMware. Run from port/zeebo.', '.DEFAULT_GOAL := all','SHELL := cmd','', 'ENGINE_GCC ?= arm-none-eabi-gcc','ENGINE_CXX ?= arm-none-eabi-g++','ENGINE_LD ?= arm-none-eabi-ld','ENGINE_COPY ?= arm-none-eabi-objcopy','ENGINE_AR ?= arm-none-eabi-ar','']
    objects={};manifest=[]
    for i,row in enumerate(rows):
        original=Path(row['object']);unit=f'unit{i:04d}';target=OUT/'obj'/(unit+'.o');target.parent.mkdir(parents=True,exist_ok=True)
        flags=[];args=row['command'][1:];n=0
        while n<len(args):
            arg=args[n];n+=1
            if arg in ('-include','-isystem','-o','-MF','-MT','-MQ'):n+=1;continue
            if arg=='-c':continue
            if arg.startswith(('-I','-D','-U')):continue
            if arg.endswith(('.c','.cpp','.cc')):continue
            flags.append(arg)
        source=Path(row['vm_source']);rsp=OUT/'args'/(unit+'.rsp')
        write(rsp,'\n'.join(quote(a) for a in flags+['-c',relative(source),'-o',relative(target)])+'\n')
        compiler='$(ENGINE_CXX)' if source.suffix=='.ii' else '$(ENGINE_GCC)'
        lines += [relative(target)+': '+relative(source)+' '+relative(rsp),'\t"'+compiler+'" @"'+relative(rsp)+'"','']
        objects[str(original)]=relative(target)
        manifest.append({'source':row['source'],'input':relative(source),'sha256':hashlib.file_digest(source.open('rb'),'sha256').hexdigest(),'object':relative(target)})
    records=[]
    for line in (engine.audit_source.RECORD/'log.txt').read_text().splitlines():
        cwd,tool,a=line.split('\t',2);records.append((cwd,tool,shlex.split(a)))
    def input_object(dc):return objects[str(engine.OUT/'obj'/dc.split('/obj/',1)[-1])]
    keeps={a[-1]:([a[i+1][1:] if a[i+1].startswith('_') else a[i+1] for i,x in enumerate(a) if x=='-G'],[a[i+1] for i,x in enumerate(a) if x=='--redefine-sym']) for _,tool,a in records if tool=='sh-elf-objcopy' and '-G' in a}
    modules={}
    for _,tool,a in records:
        if tool!='sh-elf-ld' or '-r' not in a or '-T' not in a or not a[a.index('-o')+1].endswith('.o.tmp'):continue
        dc=a[a.index('-o')+1][:-4];name=Path(dc).stem
        target=OUT/'obj'/('module_'+name+'.o');tmp=target.with_suffix('.partial.o');aliased=target.with_suffix('.aliases.o')
        script=OUT/'scripts'/(name+'.state.ld');write(script,(LINK/(name+'.state.ld')).read_text())
        aliases=OUT/'scripts'/(name+'.aliases.ld');write(aliases,(LINK/(name+'.aliases.ld')).read_text())
        inputs=[input_object(x) for x in a if x.endswith('.o')]
        rsp=OUT/'args'/('module_'+name+'.rsp')
        write(rsp,'\n'.join(quote(x) for x in ['-r','-d','-T',relative(script),'-o',relative(tmp)]+inputs)+'\n')
        lines += [relative(target)+': '+' '.join(inputs+[relative(script),relative(aliases),relative(rsp),'resident_groups.ps1']),'\t"$(ENGINE_LD)" @"'+relative(rsp)+'"','\tpowershell.exe -NoProfile -ExecutionPolicy Bypass -File resident_groups.ps1 "'+relative(tmp)+'"','\t"$(ENGINE_LD)" -r -d -o "'+relative(aliased)+'" "'+relative(tmp)+'" "'+relative(aliases)+'"']
        keep,redefine=keeps.get(dc,([],[]));cmd=[]
        for symbol in keep:cmd+=['-G',symbol]
        for pair in redefine:
            left,right=pair.split('=');left=left[1:] if left.startswith('_') else left;right=right[1:] if right.startswith('_') else right
            cmd+=['--redefine-sym',left+'='+right]
        cmd+=[relative(aliased),relative(target)]
        copyargs=OUT/'args'/('copy_'+name+'.rsp');write(copyargs,'\n'.join(quote(x) for x in cmd)+'\n')
        lines+=['\t"$(ENGINE_COPY)" @"'+relative(copyargs)+'"',''];modules[dc]=relative(target)
    inputs=[];wraps=[]
    for cwd,tool,a in records:
        if tool!='sh-elf-g++' or '-c' in a or '-o' not in a or not a[a.index('-o')+1].endswith('re4dc-game.elf'):continue
        for x in a:
            if x.startswith('-Wl,--wrap='):wraps.append(x)
            if not x.endswith('.o') or 'coarse_skin_sh4' in x or x.endswith('obj/missing.o') or '/kosfix/' in x or '_sh4.o' in x:continue
            dc=x if x.startswith('/') else engine.posixpath.normpath(engine.posixpath.join(cwd,x))
            if dc.endswith('/platform/sh4zam_direct.o'):continue
            inputs.append(modules[dc] if dc in modules else input_object(dc))
    raw_main=input_object('/home/claude/fakedc/obj/src/game/main.o');game_main=relative(OUT/'obj/game_main.o')
    lines += [game_main+': '+raw_main,'\t"$(ENGINE_COPY)" --redefine-sym main=re4dc_game_main "'+raw_main+'" "'+game_main+'"','']
    inputs=[game_main if p==raw_main else p for p in inputs]
    resident_source=OUT/'resident_modules.cpp';write(resident_source,(LINK/'resident_modules.cpp').read_text())
    resident=relative(OUT/'obj/resident_modules.o')
    lines += [resident+': '+relative(resident_source),'\t"$(ENGINE_CXX)" -std=gnu++14 -O2 -mcpu=arm1136jf-s -marm -mfloat-abi=soft -fshort-wchar -ffunction-sections -fdata-sections -c "'+relative(resident_source)+'" -o "'+resident+'"','']
    inputs.append(resident)
    archive=relative(OUT/'re4_engine.lib');rsp=OUT/'args/archive.rsp'
    write(rsp,'\n'.join(quote(x) for x in ['rcs',archive]+inputs)+'\n')
    lines+=['all: '+archive,'',archive+': '+' '.join(inputs+[relative(rsp),relative(OUT/'link.mk')]),'\tif exist "'+archive.replace('/','\\')+'" del /q "'+archive.replace('/','\\')+'"','\t"$(ENGINE_AR)" @"'+relative(rsp)+'"','']
    write(OUT/'engine.mk','\n'.join(lines))
    for name in ('aliases.ld','manual.ld'):write(OUT/name,(LINK/name).read_text())
    linkflags=' '.join(dict.fromkeys(wraps))
    linkflags+=' -Wl,--undefined=re4dc_game_main -Tgenerated/engine-vm/aliases.ld -Tgenerated/engine-vm/manual.ld'
    linkflags+=' -Wl,--whole-archive generated/engine-vm/re4_engine.lib -Wl,--no-whole-archive'
    write(OUT/'link.mk','LD_FLAGS += '+linkflags+'$(space)\nCC_FLAGS += -DRE4DC_ENGINE_LINKED=1\nCXX_FLAGS += -DRE4DC_ENGINE_LINKED=1\n')
    write(OUT/'manifest.json',json.dumps({'units':manifest,'modules':len(modules),'archive_inputs':len(inputs),'profile':'recorded source gameplay; Zeebo GLES10 presentation'},indent=2)+'\n')
    print('VM recipe:',len(rows),'units,',len(modules),'modules,',len(inputs),'archive inputs')
if __name__=='__main__':main()
