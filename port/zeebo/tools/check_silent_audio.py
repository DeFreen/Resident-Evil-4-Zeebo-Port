"""Run the actual muted mixer with real KOS synchronization and virtual time."""
from pathlib import Path
import os,subprocess
HERE=Path(__file__).resolve().parent.parent
BIN=Path('C:/msys64/ucrt64/bin')
def main():
    out=HERE/'generated/tests/silent_audio';out.mkdir(parents=True,exist_ok=True)
    env=dict(os.environ);env['PATH']=str(BIN)+os.pathsep+env.get('PATH','')
    flags=['-O2','-DRE4_ZEEBO_HOST_TEST','-ffunction-sections','-fdata-sections','-I'+str(HERE/'tests/mute_include'),'-I'+str(HERE)]
    objects=[]
    for name in ('re4_memory.c','re4_fibers.c','re4_kos.c','tests/host_context.c','re4_aica_mixer.cpp','tests/silent_audio_test.cpp'):
        src=HERE/name;obj=out/(src.stem+'.o');objects.append(str(obj));cxx=src.suffix=='.cpp'
        subprocess.run([str(BIN/('g++.exe' if cxx else 'gcc.exe'))]+flags+['-std=gnu++14' if cxx else '-std=c99','-c',str(src),'-o',str(obj)],env=env,check=True)
    exe=out/'silent_audio_test.exe'
    subprocess.run([str(BIN/'g++.exe'),'-Wl,--gc-sections']+objects+['-o',str(exe)],env=env,check=True)
    subprocess.run([str(exe)],env=env,check=True,timeout=10)
if __name__=='__main__':main()
