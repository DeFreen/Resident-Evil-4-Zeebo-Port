"""Build test-only ARM archives from the actual exported movie translation unit.
Does not modify runtime sources, VM inputs or the installable archive.
"""
from pathlib import Path
import argparse,json,subprocess,shutil,sys
HERE=Path(__file__).resolve().parent.parent
BIN=Path('C:/Program Files (x86)/GNU Tools ARM Embedded/4.9 2015q3/bin')
parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--output',type=Path,default=HERE/'generated/tests/movie');args=parser.parse_args()
OUT=args.output;OUT.mkdir(parents=True,exist_ok=True)
report=json.loads((HERE/'generated/engine-check/report.json').read_text())
job=next(r for r in report['results'] if r['source'].replace('\\','/').endswith('/platform/native_movie.cpp'))
unit=Path(job['vm_source']).read_text()
assert 'int start(unsigned id,unsigned mask){' in unit
unit=unit.replace('int start(unsigned id,unsigned mask){','__attribute__((noinline)) int start(unsigned id,unsigned mask){',1)
unit+=r'''
extern "C" int Re4Movie_TestUpload(unsigned char* tex,unsigned char* planes){
    m=Movie{};m.tex=tex;m.width=32;m.height=16;
    plm_frame_t f{};
    f.width=32;f.height=16;f.y.width=32;f.y.height=16;f.y.data=planes;
    f.cb.width=f.cr.width=16;f.cb.height=f.cr.height=8;
    f.cb.data=planes+512;f.cr.data=planes+640;
    return yuv_upload(&f)?1:0;
}
extern "C" { volatile int Re4Movie_TestDone=0,Re4Movie_TestResult=-1; }
static void* Re4Movie_TestEntry(void*){
    m=Movie{};Re4Movie_TestResult=re4dc_movie_play_until(0x12000,0,nullptr,~0u);
    Re4Movie_TestDone=1;return nullptr;
}
extern "C" int Re4Movie_TestQueue(){
    Re4Movie_TestDone=0;Re4Movie_TestResult=-1;
    return thd_create(false,Re4Movie_TestEntry,nullptr)?1:0;
}
'''
manifest=json.loads((HERE/'generated/engine-vm/manifest.json').read_text())
member=next(Path(r['object']).name for r in manifest['units'] if r['source'].replace('\\','/').endswith('/platform/native_movie.cpp'))
flags=job['command'][:job['command'].index('-c')]
for variant in ('before','after'):
    out=OUT/variant;out.mkdir(exist_ok=True);text=unit
    if variant=='before':
        assert '= (target-base);' in text
        text=text.replace('= (target-base);','= (((uintptr_t)m.tex)&0xffffff);',1)
        assert 'if(st==RE4DC_MOVIE_RUNNING)thd_sleep(1);' in text
        text=text.replace('if(st==RE4DC_MOVIE_RUNNING)thd_sleep(1);','',1)
    src=out/'movie-test.ii';src.write_text(text);obj=out/member
    subprocess.run(flags+['-x','c++-cpp-output','-c',str(src),'-o',str(obj)],check=True,cwd=HERE)
    archive=out/'re4_engine.lib';shutil.copyfile(HERE/'generated/engine-vm/re4_engine.lib',archive)
    subprocess.run([str(BIN/'arm-none-eabi-ar.exe'),'r',str(archive),str(obj)],check=True)
    subprocess.run([sys.executable,str(HERE/'tools/check_brew.py'),'--engine','--link-only','--engine-archive',str(archive),'--image-base','0x02000000','--output',str(out/'movie.elf'),'--keep-symbol','Re4Movie_TestUpload','--keep-symbol','Re4Movie_TestQueue'],check=True,cwd=HERE)
print('Built actual ARM movie unit with test-only state access; VM archive unchanged')
