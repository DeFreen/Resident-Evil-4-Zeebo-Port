"""Execute exported VMware engine recipes with host ARM GCC, then link strictly.
Writes generated outputs only. Does not launch VMware or install a MOD/MIF.
"""
from pathlib import Path
import argparse,concurrent.futures,json,os,shlex,subprocess
import link_engine as engine
HERE=engine.HERE
BIN=engine.BIN
OUT=HERE/'generated/engine-vm'

def execute(recipe):
    target,commands=recipe
    logs=[]
    for command in commands:
        if command.startswith('if exist '):
            # Only this generated archive is replaced by the recipe.
            (OUT/'re4_engine.lib').unlink(missing_ok=True)
            continue
        for variable,name in [('ENGINE_CXX','g++'),('ENGINE_GCC','gcc'),('ENGINE_LD','ld'),('ENGINE_COPY','objcopy'),('ENGINE_AR','ar')]:
            command=command.replace('$('+variable+')',str(BIN/('arm-none-eabi-'+name+'.exe')).replace('\\','/'))
        args=shlex.split(command)
        if args[0]=='powershell.exe':
            args[0]=str(Path(os.environ['SystemRoot'])/'System32/WindowsPowerShell/v1.0/powershell.exe')
        result=subprocess.run(args,cwd=HERE,capture_output=True,text=True)
        logs.append(result.stdout+result.stderr)
        if result.returncode:raise RuntimeError(target+'\n'+''.join(logs))
    return target

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--incremental',action='store_true')
    options=parser.parse_args()
    dependencies={}
    def needed(recipe):
        if not options.incremental:return True
        target=HERE/recipe[0]
        return not target.exists() or any(not (HERE/p).exists() or (HERE/p).stat().st_mtime_ns>target.stat().st_mtime_ns for p in dependencies[recipe[0]])
    recipes=[];current=None
    for line in (OUT/'engine.mk').read_text().splitlines():
        if line.startswith('\t'):
            current[1].append(line.strip())
        elif line.startswith('generated/') and ': ' in line:
            target,deps=line.split(': ',1);current=[target,[]];recipes.append(current);dependencies[target]=deps.split()
    units=[r for r in recipes if '/unit' in r[0]]
    other=[r for r in recipes if r not in units and r[1]]
    selected=[r for r in units if needed(r)]
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        for n,target in enumerate(pool.map(execute,selected),1):
            if n%50==0 or n==len(selected):print('VM inputs compiled:',n,'/',len(selected),flush=True)
    for recipe in other:
        if needed(recipe):execute(recipe)
    command=json.loads((engine.OUT/'link-command.json').read_text())
    start=next(i for i,arg in enumerate(command) if arg.endswith('/AEEAppGen.o') or arg.endswith('\\AEEAppGen.o'))
    # Original strict-link flags, native Zeebo objects, and the exported archive.
    platform=list((HERE/'generated/arm-check').glob('*.o'))
    platform=[p for p in platform if p.name!='fdlibm_layout_test.o']
    args=command[:start]+[str(p) for p in platform]+['-Wl,--whole-archive',str(OUT/'re4_engine.lib'),'-Wl,--no-whole-archive',str(OUT/'aliases.ld'),str(OUT/'manual.ld'),'-lm']
    elf=OUT/'re4_zeebo_vm_recipe.elf'
    args[args.index('-o')+1]=str(elf)
    rsp=OUT/'recipe-link.rsp'
    rsp.write_text('\n'.join(json.dumps(x.replace('\\','/')) for x in args[1:]))
    result=subprocess.run([args[0],'@'+str(rsp)],cwd=HERE,capture_output=True,text=True)
    (OUT/'recipe-link.log').write_text(result.stdout+result.stderr)
    if result.returncode:raise RuntimeError(result.stderr)
    subprocess.run([str(BIN/'arm-none-eabi-size.exe'),str(elf)],check=True)
    (OUT/'verification.json').write_text(json.dumps({'compiled_vm_inputs':len(units),'compiled_this_run':len(selected),'archive_linked':True,'elf':str(elf),'console_tested':False},indent=2))
    print('VM archive linked successfully; no missing-symbol stubs.',flush=True)
if __name__=='__main__':main()
