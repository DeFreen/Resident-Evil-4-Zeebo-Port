"""Regression: run generated platform/vi.cpp with real KOS/fibers on the host."""
from pathlib import Path
import os,subprocess
HERE=Path(__file__).resolve().parent.parent
BIN=Path('C:/msys64/ucrt64/bin')
def main():
    out=HERE/'generated/tests/retrace';out.mkdir(parents=True,exist_ok=True)
    env=dict(os.environ);env['PATH']=str(BIN)+os.pathsep+env.get('PATH','')
    common=['-O2','-g','-DRE4_ZEEBO_HOST_TEST','-ffunction-sections','-fdata-sections','-I'+str(HERE/'tests/retrace_include'),'-I'+str(HERE),'-I'+str(HERE/'generated/engine-check/source/port/dreamcast/game/platform/include')]
    sources=['re4_memory.c','re4_fibers.c','re4_kos.c','tests/host_context.c','tests/retrace_test.cpp','generated/engine-check/source/port/dreamcast/game/platform/vi.cpp']
    objects=[]
    for name in sources:
        src=HERE/name;obj=out/(src.stem+'.o');objects.append(str(obj));cxx=src.suffix=='.cpp'
        subprocess.run([str(BIN/('g++.exe' if cxx else 'gcc.exe'))]+common+['-std=gnu++14' if cxx else '-std=c99','-c',str(src),'-o',str(obj)],env=env,check=True)
    exe=out/'retrace_test.exe'
    subprocess.run([str(BIN/'g++.exe'),'-Wl,--gc-sections']+objects+['-o',str(exe)],env=env,check=True)
    # The original spin wait hangs here; timeout makes that regression explicit.
    subprocess.run([str(exe)],env=env,check=True,timeout=10)
if __name__=='__main__':main()
