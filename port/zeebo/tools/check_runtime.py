#!/usr/bin/env python3
"""Build and run the portable runtime C tests on a Windows host (not a MOD).
Use --compiler for a native Windows GCC. The ARM context is tested separately.
"""
import argparse
import os
from pathlib import Path
import subprocess
HERE=Path(__file__).resolve().parent.parent
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--compiler',type=Path,default=Path('C:/msys64/ucrt64/bin/gcc.exe'))
    p.add_argument('--package',type=Path,default=HERE/'DEVICE/re4_zeebo/data/game.zpk')
    p.add_argument('--no-package',action='store_true',help='Run scheduling/memory checks without re-reading the full package')
    args=p.parse_args();out=HERE/'generated/tests/runtime_test.exe';out.parent.mkdir(parents=True,exist_ok=True)
    env=dict(os.environ);env['PATH']=str(args.compiler.parent)+os.pathsep+env.get('PATH','')
    sources=['tests/runtime_test.c','tests/host_context.c','re4_memory.c','re4_fibers.c','re4_kos.c','re4_fs.c','re4_package.c','re4_validation.c','vendor/miniz/miniz.c']
    cmd=[str(args.compiler),'-std=c99','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function','-DRE4_ZEEBO_HOST_TEST']
    cmd+=['-D'+x for x in ('MINIZ_NO_STDIO','MINIZ_NO_TIME','MINIZ_NO_ARCHIVE_APIS','MINIZ_NO_ZLIB_APIS')]
    cmd+=['-I'+str(HERE),'-I'+str(HERE/'vendor/miniz')]+[str(HERE/x) for x in sources]+['-o',str(out)]
    subprocess.run(cmd,env=env,check=True)
    subprocess.run([str(out)]+([] if args.no_package else [str(args.package)]),env=env,check=True)
if __name__=='__main__':main()
