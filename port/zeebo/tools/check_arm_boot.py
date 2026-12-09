"""Run the linked ARM engine with its real runtime/package reader under Unicorn.
This is a CPU/memory diagnostic, NOT a Zeebo/GPU emulator. Firmware allocation,
clock, logging and package I/O are supplied by the host; GLES presentation is
intercepted and explicitly recorded as unvalidated.
Dependency (host, local only): pip --target generated/arm-emulator-deps unicorn==2.1.4
"""
from pathlib import Path
import argparse,json,re,struct,subprocess,sys,time
HERE=Path(__file__).resolve().parent.parent
sys.path.insert(0,str(HERE/'generated/arm-emulator-deps'))
from unicorn import Uc,UcError,UC_ARCH_ARM,UC_MODE_ARM,UC_HOOK_CODE,UC_HOOK_MEM_INVALID
from unicorn.arm_const import UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_SP,UC_ARM_REG_LR,UC_ARM_REG_PC
REGS=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]
NM=Path(r'C:/Program Files (x86)/GNU Tools ARM Embedded/4.9 2015q3/bin/arm-none-eabi-nm.exe')

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--elf',type=Path,default=HERE/'generated/engine-vm/re4_zeebo_vm_recipe.elf')
    ap.add_argument('--host-softfloat',action='store_true',help='Diagnostic finite IEEE arithmetic service; GCC soft-float instructions not under test')
    ap.add_argument('--host-decompress',action='store_true',help='Diagnostic storage service: host raw-deflate/CRC, same package bytes; C reader not under test')
    ap.add_argument('--fast-room-test',action='store_true',help='Diagnostic only: bypass frontend through real titleExit and model intro SKIP')
    ap.add_argument('--gameplay-ticks',type=int,default=3,help='GameMainLoop calls required by --room-start')
    ap.add_argument('--room-start',action='store_true',help='Follow New Game through intro skip to three gameMain ticks')
    ap.add_argument('--steps',type=int,default=1200)
    ap.add_argument('--crc-fixture',action='store_true',help='Real ARM CRC replacement against IEEE known and full-block values')
    ap.add_argument('--vram-fixture',action='store_true',help='Real PVR pool excludes CPU TA banks and stays inside 4 MiB')
    ap.add_argument('--distance-fixture',action='store_true',help='ARM far clipping/fog ramp, HUD bypass and original alpha')
    ap.add_argument('--silent-memory-fixture',action='store_true',help='Muted AICA control RAM/readback and bounded sample transfers')
    ap.add_argument('--math-fixture',action='store_true',help='Actual ARM math/SDK matrices: finite known-value projection and look-at')
    ap.add_argument('--sat-fixture',action='store_true',help='Real SAT blockInit: relative sibling/child links and second initialization')
    ap.add_argument('--terminal-fixture',action='store_true',help='Run actual missing-resource handler/engine failure on a real KOS fiber')
    ap.add_argument('--movie-fixture',action='store_true',help='Actual ARM movie unit: YUV address and cooperative owner loop')
    ap.add_argument('--renderer-fixture',action='store_true',help='Actual ARM TA renderer: repeated texture, VRAM and palette invalidation')
    ap.add_argument('--renderer',action='store_true',help='Execute real TA parser/texture decoder against a traced IGL call sink')
    ap.add_argument('--room-table',action='store_true',help='Exercise actual cRoomJmp relocation and second construction')
    ap.add_argument('--start',action='store_true',help='Pulse real controller A/Start and follow title exit into GameTask')
    ap.add_argument('--output',type=Path,default=HERE/'generated/arm-boot')
    args=ap.parse_args();out=args.output;out.mkdir(parents=True,exist_ok=True)
    if args.fast_room_test:args.room_start=True
    if args.room_start:args.start=True
    if args.renderer_fixture or args.distance_fixture:args.renderer=True
    uc=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    uc.mem_map(0x20000000,0x02000000)
    uc.mem_map(0x13000000,0x00200000);uc.mem_map(0x14000000,0x10000);uc.mem_map(0xfffff000,0x1000)
    data=args.elf.read_bytes();po=struct.unpack_from('<I',data,28)[0];ps,pn=struct.unpack_from('<HH',data,42)
    loads=[struct.unpack_from('<8I',data,po+i*ps) for i in range(pn)]
    module_base=min(row[2] for row in loads if row[0]==1)
    if module_base:uc.mem_map(module_base-4096,0x00801000)
    else:uc.mem_map(0,0x00800000)
    for i in range(pn):
        t,fo,va,pa,fs,ms,flags,al=struct.unpack_from('<8I',data,po+i*ps)
        if t==1:uc.mem_write(va,data[fo:fo+fs])
    symbols={}
    for line in subprocess.check_output([str(NM),'-n',str(args.elf)],text=True).splitlines():
        fields=line.split()
        if len(fields)==3:
            try:symbols[fields[2]]=int(fields[0],16)
            except ValueError:pass
    names=sorted((a,n) for n,a in symbols.items())
    state={'now':1000,'bump':0x20000000,'logs':[],'presented_transport':0,'failure':None,'package_reads':0,'draw_calls':0,'texture_uploads':0,'scenes':[]}
    package=(HERE/'DEVICE/re4_zeebo/data/game.zpk').open('rb');package_size=package.seek(0,2)
    log=(out/'boot.log').open('w',encoding='utf-8')
    def near(a):
        import bisect
        i=bisect.bisect_right(names,(a,'\uffff'))-1
        return '%08x %s+0x%x'%(a,names[i][1],a-names[i][0]) if i>=0 else '%08x'%a
    def cstr(a):
        if not a:return '<NULL>'
        result=bytearray()
        for i in range(0,4096,64):
            part=bytes(uc.mem_read(a+i,64));n=part.find(b'\0');result.extend(part if n<0 else part[:n])
            if n>=0:break
        return result.decode('utf-8','replace')
    def record(s):
        if args.start and 'fixture: state title=5/1 ' in s:state['title_choose']=state.get('step',0)
        if args.start and 'fixture: state card=5/3 ' in s:state['card_choose']=state.get('step',0)
        state['logs'].append(s);log.write('[%u ms] %s\n'%(state['now'],s));log.flush()
        if len(state['logs'])%40==0 or 'ENGINE:' in s or 'BOOT:' in s:print(s.strip(),flush=True)
    def ret(value=0):
        uc.reg_write(UC_ARM_REG_R0,int(value)&0xffffffff);uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
    def install(name,fn):
        if name not in symbols:return
        def cb(u,a,size,user):fn(*[u.reg_read(r) for r in REGS])
        uc.hook_add(UC_HOOK_CODE,cb,begin=symbols[name],end=symbols[name])
    if args.host_softfloat:
        # Speed up standard finite compiler arithmetic only. SDK matrices and
        # game code still execute on ARM. Special operands/results retain the
        # original GCC implementation. This is a diagnostic service, never a
        # production replacement or a hardware timing measurement.
        import math,operator
        state['host_softfloat']=True;state['host_softfloat_calls']=0
        f32=lambda x:struct.unpack('<f',struct.pack('<I',x))[0]
        f64=lambda lo,hi:struct.unpack('<d',struct.pack('<II',lo,hi))[0]
        def arithmetic(kind,op):
            def run(a,b,c,d):
                x,y=(f64(a,b),f64(c,d)) if kind=='d' else (f32(a),f32(b))
                if not (math.isfinite(x) and math.isfinite(y)):return
                try:
                    z=op(x,y)
                    if not math.isfinite(z):return
                    encoded=struct.pack('<d' if kind=='d' else '<f',z)
                except (ZeroDivisionError,OverflowError):return
                if kind=='d':
                    lo,hi=struct.unpack('<II',encoded);uc.reg_write(UC_ARM_REG_R1,hi);ret(lo)
                else:ret(struct.unpack('<I',encoded)[0])
                state['host_softfloat_calls']+=1
            return run
        for kind in ('f','d'):
            for suffix,op in [('add',operator.add),('sub',operator.sub),('mul',operator.mul)]+([('div',operator.truediv)] if kind=='d' else []):
                install('__aeabi_'+kind+suffix,arithmetic(kind,op))
    if args.host_softfloat:
        def standard_sqrt(lo,hi,*_):
            x=struct.unpack('<d',struct.pack('<II',lo,hi))[0]
            if not math.isfinite(x) or x<0:return
            a,b=struct.unpack('<II',struct.pack('<d',math.sqrt(x)))
            uc.reg_write(UC_ARM_REG_R1,b);ret(a);state['host_softfloat_calls']+=1
        install('sqrt',standard_sqrt)
        install('__ieee754_sqrt',standard_sqrt)
    # The BREW loader supplies AEEHelperFuncs immediately before the module.
    # Model these imports explicitly; absence of firmware is not a game fault.
    helper_header=Path('D:/oot/Qualcomm/Brew MP SDK/Platforms/BREW 4.0.2 SP19/sdk/inc/AEEStdLib.h').read_text(errors='replace')
    helper_body=helper_header.split('struct AEEHelperFuncs\n{',1)[1].split('\n};',1)[0]
    helpers=re.findall(r'\(\s*\*\s*(\w+)\s*\)',helper_body)
    uc.mem_write((module_base-4)&0xffffffff,struct.pack('<I',0x14000800))
    def clock_value():
        # CPU diagnostics need clock progress inside bounded polling loops too.
        # This is modeled time, never an emulated hardware/FPS measurement.
        state['clock_polls']=state.get('clock_polls',0)+1
        if state['clock_polls']%100==0:state['now']+=1
        return state['now']
    def helper_hook(index,name):
        address=0x14002000+16*index
        def imported(u,a,size,user):
            if name in ('aee_GetTimeMS','aee_GetUpTimeMS'):ret(clock_value());return
            if name=='aee_GetSeconds':ret(state['now']//1000);return
            if name in symbols:u.reg_write(UC_ARM_REG_PC,symbols[name]);return
            raise RuntimeError('Unmodeled BREW helper '+name+' index '+str(index))
        uc.hook_add(UC_HOOK_CODE,imported,begin=address,end=address)
        return address
    for i,name in enumerate(helpers):uc.mem_write(0x14000800+i*4,struct.pack('<I',helper_hook(i,name)))
    raw_free=[(0x20000000,0x02000000)];raw_live={}
    def alloc(n,*_):
        size=(max(n,1)+31)&~31
        for i,(a,space) in enumerate(raw_free):
            if space<size:continue
            if space==size:raw_free.pop(i)
            else:raw_free[i]=(a+size,space-size)
            raw_live[a]=size;state['bump']=max(state['bump'],a+size);ret(a);return
        ret(0)
    def free(a,*_):
        if a:
            if a not in raw_live:raise RuntimeError('Unknown raw free %08x'%a)
            raw_free.append((a,raw_live.pop(a)));raw_free.sort();merged=[]
            for at,n in raw_free:
                if merged and merged[-1][0]+merged[-1][1]==at:merged[-1]=(merged[-1][0],merged[-1][1]+n)
                else:merged.append((at,n))
            raw_free[:]=merged
        ret()
    install('Re4Zeebo_RawAlloc',alloc)
    install('Re4Zeebo_RawFree',free)
    install('Re4Zeebo_Milliseconds',lambda *_:ret(clock_value()))
    def output(p,*_):record(cstr(p));ret()
    install('Re4Zeebo_Log',output)
    def stop(msg,*_):state['failure']='ENGINE failure: '+cstr(msg);record(state['failure']);uc.emu_stop()
    if not args.terminal_fixture:install('Re4Engine_Fail',stop)
    def draw(scene,*_):
        words=struct.unpack('<4I',bytes(uc.mem_read(scene,16)))
        state['scenes'].append({'bytes':words[1],'width':words[2],'height':words[3]})
        state['presented_transport']+=1
        if state['presented_transport']==1:record('HOST: GLES transport reached; GPU/image NOT tested')
        ret(0)
    if not args.renderer:install('Re4Renderer_Draw',draw)
    else:
        import math
        gl_header=Path('D:/oot/Qualcomm/Brew MP SDK/Platforms/BREW 4.0.2 SP19/sdk/inc/AEEGL.h').read_text(errors='replace')
        body=gl_header.split('AEEINTERFACE (IGL)',1)[1].split('};',1)[0]
        glnames=['AddRef','Release','QueryInterface']+re.findall(r'\(\s*\*\s*(gl\w+)\s*\)',body)
        uc.mem_write(0x13003080,struct.pack('<I',0x13005000))
        uc.mem_write(0x13003000,struct.pack('<13I',0x13003080,0,0,0,0,0,0,320,240,10,640,480,1))
        def gl_hook(index,name):
            addr=0x14008000+index*16
            def glcall(u,a,size,user):
                v=[u.reg_read(r) for r in REGS]
                if name=='glGenTextures':
                    for j in range(v[0]):u.mem_write(v[1]+j*4,struct.pack('<I',1+state['texture_uploads']+j))
                elif name in ('glActiveTexture','glClientActiveTexture'):
                    state['active_texture' if name=='glActiveTexture' else 'client_texture']=v[0]-0x84c0
                elif name in ('glEnable','glDisable') and v[0]==0xde1:
                    state.setdefault('textures_on',{})[state.get('active_texture',0)]=name=='glEnable'
                elif name=='glTexCoordPointer':
                    state.setdefault('uv_arrays',{})[state.get('client_texture',0)]=v
                elif name=='glColorPointer':state['color_array']=v
                elif name=='glTexEnvx':
                    state.setdefault('tex_env',{}).setdefault(state.get('active_texture',0),{})[v[1]]=v[2]
                elif name=='glClearColorx':state['clear_color']=v
                elif name=='glTexImage2D':
                    sp=u.reg_read(UC_ARM_REG_SP);height=struct.unpack('<I',bytes(u.mem_read(sp,4)))[0]
                    px=struct.unpack('<I',bytes(u.mem_read(sp+16,4)))[0]
                    if not(0<v[3]<=256 and 0<height<=256):raise RuntimeError('Texture dimensions out of profile')
                    if px:
                        import zlib
                        format_,type_=struct.unpack('<II',bytes(u.mem_read(sp+8,8)))
                        pixel_bytes={0x1906:1,0x1907:3,0x1908:4}.get(format_,2) if type_==0x1401 else 2
                        state.setdefault('upload_crcs',[]).append(zlib.crc32(bytes(u.mem_read(px,v[3]*height*pixel_bytes))))
                    state['texture_uploads']+=1
                elif name=='glTexParameterx':state['sampler_calls']=state.get('sampler_calls',0)+1
                elif name=='glVertexPointer':state['vertex_array']=v
                elif name=='glDrawArrays':
                    state['draw_calls']+=1
                    if state.get('room_main_ticks',0)>0:state['room_draw_calls']=state.get('room_draw_calls',0)+1
                    if v[2]>384 or v[2]%3:raise RuntimeError('Unexpected triangle batch size')
                    size,kind,stride,ptr=state['vertex_array']
                    import zlib
                    state.setdefault('vertex_crcs',[]).append(zlib.crc32(bytes(u.mem_read(ptr+v[1]*stride,v[2]*stride))))
                    if args.distance_fixture:
                        verts=[];uv_array=state['uv_arrays'][1]
                        for j in range(v[1],v[1]+v[2]):
                            xyz=struct.unpack('<4f',bytes(u.mem_read(ptr+j*stride,16)))
                            foguv=struct.unpack('<2f',bytes(u.mem_read(uv_array[3]+j*uv_array[2],8)))
                            color=struct.unpack('<I',bytes(u.mem_read(state['color_array'][3]+j*stride,4)))[0]
                            verts.append({'distance':xyz[3]*64,'fog_u':foguv[0],'alpha':color>>24})
                        state.setdefault('distance_draws',[]).append({'fog_on':state.get('textures_on',{}).get(1,False),'vertices':verts})
                    for j in range(v[1],v[1]+v[2]):
                        pos=struct.unpack('<4f',bytes(u.mem_read(ptr+j*stride,16)))
                        if not all(math.isfinite(x) for x in pos):raise RuntimeError('Nonfinite GLES vertex')
                ret(0)
            uc.hook_add(UC_HOOK_CODE,glcall,begin=addr,end=addr)
            return addr
        for i,name in enumerate(glnames):uc.mem_write(0x13005000+i*4,struct.pack('<I',gl_hook(i,name)))
        install('Re4GLES_MakeCurrent',lambda *_:ret(1))
        def present(*_):
            state['presented_transport']+=1
            if state.get('room_main_ticks',0)>0:state['room_presented_frames']=state.get('room_presented_frames',0)+1
            if state['draw_calls']:record('HOST: real TA renderer emitted draw calls=%u uploads=%u; GPU/image NOT tested'%(state['draw_calls'],state['texture_uploads']))
            ret(1)
        install('Re4GLES_Present',present)

    def gettime(p,*_):
        if p:uc.mem_write(p,struct.pack('<II',state['now']//1000,state['now']%1000*1000))
        ret()
    install('_gettimeofday',gettime)
    def io(u,a,size,user):
        context,offset,dest,n=[u.reg_read(r) for r in REGS]
        package.seek(offset);b=package.read(n);u.mem_write(dest,b);state['package_reads']+=1;ret(len(b))
    uc.hook_add(UC_HOOK_CODE,io,begin=0x14000100,end=0x14000100)
    if args.host_decompress:
        import zlib
        from prepare_assets import HEADER,FILE,BLOCK
        package.seek(0);header=HEADER.unpack(package.read(64))
        files=[FILE.unpack(package.read(FILE.size)) for _ in range(header[4])]
        blocks=[BLOCK.unpack(package.read(BLOCK.size)) for _ in range(header[5])]
        cache={};state['host_storage_decode']=True;state['host_decoded_blocks']=0
        def host_read(p,fi,pos,dest):
            n=struct.unpack('<I',bytes(uc.mem_read(uc.reg_read(UC_ARM_REG_SP),4)))[0]
            if fi>=len(files) or (not dest and n):ret(-1);return
            row=files[fi];n=min(n,max(0,row[3]-pos));data=bytearray()
            while len(data)<n:
                block_id=row[1]+pos//65536;within=pos%65536
                if block_id not in cache:
                    at,stored,raw,crc,codec=blocks[block_id]
                    package.seek(at);encoded=package.read(stored)
                    decoded=zlib.decompress(encoded,-15) if codec else encoded
                    if len(decoded)!=raw or zlib.crc32(decoded)!=crc:raise RuntimeError('Host storage CRC/size mismatch')
                    if len(cache)>=4:cache.pop(next(iter(cache)))
                    cache[block_id]=decoded;state['host_decoded_blocks']+=1
                take=min(n-len(data),len(cache[block_id])-within)
                data.extend(cache[block_id][within:within+take]);pos+=take
            if data:uc.mem_write(dest,bytes(data))
            ret(n)
        install('Re4Pack_Read',host_read)
    def invalid(u,access,address,size,value,user):
        state['failure']='invalid memory access=%d address=%08x bytes=%d PC=%s LR=%s'%(access,address,size,near(u.reg_read(UC_ARM_REG_PC)),near(u.reg_read(UC_ARM_REG_LR)))
        record(state['failure']);return False
    uc.hook_add(UC_HOOK_MEM_INVALID,invalid)
    def nullpc(u,a,size,user):
        state['failure']='unexpected execution at NULL; LR='+near(u.reg_read(UC_ARM_REG_LR));record(state['failure']);uc.emu_stop()
    uc.hook_add(UC_HOOK_CODE,nullpc,begin=0,end=0)
    def call(name,*params):
        for r in REGS:uc.reg_write(r,0)
        for r,v in zip(REGS,params):uc.reg_write(r,int(v)&0xffffffff)
        uc.reg_write(UC_ARM_REG_SP,0x131ff000);uc.reg_write(UC_ARM_REG_LR,0x14000000)
        for i,v in enumerate(params[4:]):uc.mem_write(0x131ff000+i*4,struct.pack('<I',int(v)&0xffffffff))
        pc=symbols[name];uc.reg_write(UC_ARM_REG_PC,pc)
        for chunk in range(100):
            uc.emu_start(uc.reg_read(UC_ARM_REG_PC),0x14000000,count=20000000)
            if state['failure']:raise RuntimeError(state['failure'])
            if uc.reg_read(UC_ARM_REG_PC)==0x14000000:return uc.reg_read(UC_ARM_REG_R0)
            record('HOST: long CPU call %s chunk=%u PC=%s LR=%s'%(name,chunk+1,near(uc.reg_read(UC_ARM_REG_PC)),near(uc.reg_read(UC_ARM_REG_LR))))
        raise RuntimeError('instruction limit in '+name+' PC='+near(uc.reg_read(UC_ARM_REG_PC)))
    if args.start:
        state['title_exit']=False;state['game_task']=False;state['step']=0
        def input_state(p,*_):
            # Real public input mapping: A=ACTION, Start=START, released between presses.
            pressed=state['presented_transport']>0 and state['step']%45<5
            buttons=0x60 if pressed else 0
            age=state['step']-state.get('card_choose',-10000)
            if 0<=age<5:buttons=4 # up: choose continue without VMU, through actual UI
            elif 5<=age<10:buttons=0
            elif 10<=age<15:buttons=0x20
            age=state['step']-state.get('title_choose',-10000)
            if 0<=age<30:buttons=4 if age%10<5 else 0 # move to New Game, clamped at first entry
            elif 30<=age<35:buttons=0x60
            uc.mem_write(p,struct.pack('<Ibbxx',buttons,0,0));ret()
        install('Re4Input_GetState',input_state)
        def phase_hook(marker):
            def reached(u,a,size,user):
                if not state[marker]:record('HOST: reached '+marker+' PC='+near(a))
                state[marker]=True
            return reached
        if args.room_start:
            state['room_main_ticks']=0
            def room_tick(u,a,size,user):
                state['room_main_ticks']+=1
                if state['room_main_ticks']==1:record('HOST: reached real gameMainLoop')
            for n,a in symbols.items():
                if n in ('gameMainLoop','_Z12gameMainLoopv'):uc.hook_add(UC_HOOK_CODE,room_tick,begin=a,end=a)
        for marker,pattern in [('title_exit','titleExit'),('game_task','GameTask')]:
            found=[(n,a) for n,a in symbols.items() if pattern in n and not n.startswith('__')]
            for name,address in found:
                if pattern=='GameTask' and 'GameTaskExit' in name:continue
                uc.hook_add(UC_HOOK_CODE,phase_hook(marker),begin=address,end=address)
    if args.fast_room_test:
        state['frontend_bypassed_for_diagnostic']=True
        def fast_title(u,a,size,user):
            w=u.reg_read(UC_ARM_REG_R0);u.mem_write(w,b'\x07')
            u.mem_write(symbols['Joy']+0x14,struct.pack('<I',0x1100))
            u.reg_write(UC_ARM_REG_PC,symbols['_Z9titleExitP9TitleWork'])
            record('HOST: diagnostic frontend bypass -> real titleExit')
        name=next(n for n in symbols if '13titleNintendo' in n)
        uc.hook_add(UC_HOOK_CODE,fast_title,begin=symbols[name],end=symbols[name])
        install('re4dc_movie_play',lambda *_:ret(2)) # real caller executes qualified source skip completion
    if args.crc_fixture:
        try:
            import zlib
            src=0x13080000
            state['crc_vectors']=[]
            for payload in (b'',b'123456789',bytes((i*73+(i>>8))&255 for i in range(65536))):
                uc.mem_write(src,payload or b'0')
                got=call('mz_crc32',0,src,len(payload));want=zlib.crc32(payload)
                if got!=want:raise RuntimeError('ARM scenery CRC mismatch')
                state['crc_vectors'].append({'bytes':len(payload),'crc':got})
            state['crc_fixture']='PASS: unchanged IEEE CRC (empty, known vector and 64 KiB)'
        except (UcError,RuntimeError) as e:state['failure']=str(e)
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k!='logs'},indent=2));return bool(state['failure'])
    if args.vram_fixture:
        try:
            call('Re4Memory_SetImage',module_base,symbols['end'])
            if call('pvr_init_defaults')!=0:raise RuntimeError('4 MiB PVR init failed')
            pool=call('pvr_mem_available');state['texture_pool_bytes']=pool
            if pool<2800000:raise RuntimeError('CPU TA banks still consume virtual texture pool')
            ptr=call('pvr_mem_malloc',pool-32)
            if not ptr or call('pvr_mem_malloc',64):raise RuntimeError('VRAM pool did not enforce backing limit')
            base=struct.unpack('<I',bytes(uc.mem_read(symbols['re4dc_pvr_vram'],4)))[0]
            if not(base<=ptr and ptr+pool-32<=base+4*1024*1024):raise RuntimeError('Texture allocation outside 4 MiB backing')
            call('pvr_mem_free',ptr)
            if call('pvr_mem_available')!=pool:raise RuntimeError('Texture pool free mismatch')
            info=0x13018000;call('Re4Memory_Info',info)
            live=struct.unpack('<I',bytes(uc.mem_read(info,4)))[0];state['pvr_live_bytes']=live
            if live>=7*1024*1024:raise RuntimeError('PVR retained old 8 MiB backing')
            state['vram_fixture']='PASS: 4 MiB backing, CPU TA storage separate, bounded texture pool and reclamation'
        except (UcError,RuntimeError) as e:state['failure']=str(e)
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k!='logs'},indent=2));return bool(state['failure'])
    if args.silent_memory_fixture:
        try:
            call('Re4Memory_SetImage',module_base,symbols['end']);call('Re4Kos_Init');call('snd_init')
            info=0x13018000;src=info+128;dst=src+64
            call('Re4Memory_Info',info);live=struct.unpack('<I',bytes(uc.mem_read(info,4)))[0]
            if live>300000:raise RuntimeError('Muted AICA retained sample RAM')
            payload=bytes(range(32));uc.mem_write(src,payload)
            call('spu_memload',0x20000,src,32);call('spu_memread',dst,0x20000,32)
            if bytes(uc.mem_read(dst,32))!=payload:raise RuntimeError('AICA channel control readback mismatch')
            call('spu_memload',0x1ffff0,src,32);call('spu_memread',dst,0x1ffff0,32)
            if bytes(uc.mem_read(dst,32))!=bytes(32):raise RuntimeError('Unbacked muted sample readback')
            call('g2_write_32',0x00820004,0x12345678)
            if call('g2_read_32',0x00820004)!=0x12345678:raise RuntimeError('AICA mailbox/register readback mismatch')
            call('g2_write_32',0x009ffffc,0x12345678)
            if call('g2_read_32',0x009ffffc)!=0:raise RuntimeError('Unbacked muted G2 sample read')
            state['silent_backing_bytes']=live;state['silent_memory_fixture']='PASS: control RAM and bounded unbacked sample transfers'
        except (UcError,RuntimeError) as e:state['failure']=str(e)
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k!='logs'},indent=2));return bool(state['failure'])
    if args.distance_fixture:
        try:
            call('Re4Memory_SetImage',module_base,symbols['end'])
            vram=call('Re4Memory_Alloc',8*1024*1024,32)
            uc.mem_write(symbols['re4dc_pvr_vram'],struct.pack('<I',vram))
            scene=0x13010000;stream=0x13012000;ta=bytearray()
            def tri(depths,mode=0,list_=0,alpha=255,unique=0):
                ta.extend(struct.pack('<8I',0x80000000|(list_<<24),(6<<29)|(unique<<26),(mode<<22)|(1<<20),0,0,0,0,0))
                for j,((x,y),d) in enumerate(zip(((10,10),(100,10),(10,100)),depths)):
                    ta.extend(struct.pack('<I5fII',0xf0000000 if j==2 else 0xe0000000,x,y,1/d,0,0,(alpha<<24)|0xffffff,0))
            tri((3000,3000,3000));tri((6000,6000,6000),unique=1)
            tri((9000,9000,9000)) # entirely rejected
            tri((7000,9000,9000));tri((9000,9000,9000),mode=2)
            ta.extend(bytes(32));tri((6000,6000,6000),list_=2,alpha=128);ta.extend(bytes(32))
            uc.mem_write(stream,bytes(ta));header=struct.pack('<4I3f2I',stream,len(ta),640,480,0,0,0,2,128)
            uc.mem_write(scene,header+bytes(1024*4)+struct.pack('<II',0x635e52,0)+bytes(128*4+4))
            call('Re4Renderer_Attach',0x13003000);call('Re4Renderer_Draw',scene)
            draws=state.get('distance_draws',[])
            if len(draws)!=5:raise RuntimeError('Expected 5 draws after far rejection, got '+str(len(draws)))
            a,b,c,h,t=draws
            if any(abs(v['fog_u']-.25)>1e-5 for v in a['vertices']):raise RuntimeError('Near geometry fogged')
            if any(abs(v['fog_u']-.5)>1e-5 for v in b['vertices']):raise RuntimeError('Mid-distance fog ramp mismatch')
            if any(v['distance']>8000.1 for v in c['vertices']):raise RuntimeError('Far-crossing triangle not clipped')
            if not any(abs(v['distance']-8000)<.1 and abs(v['fog_u']-.75)<1e-4 for v in c['vertices']):raise RuntimeError('Far seam is not fully fogged')
            if h['fog_on'] or any(abs(v['distance']-9000)>.1 for v in h['vertices']):raise RuntimeError('HUD was clipped/fogged')
            if not t['fog_on'] or any(v['alpha']!=128 for v in t['vertices']):raise RuntimeError('Transparent alpha changed by fog')
            env=state['tex_env'][1]
            if (env.get(0x8571),env.get(0x8572),env.get(0x8588))!=(0x8575,0x1e01,0x8578):raise RuntimeError('Post-texture fog combiner/alpha state mismatch')
            bits=lambda x:struct.unpack('<I',struct.pack('<f',x))[0]
            value=lambda x:struct.unpack('<f',struct.pack('<I',x))[0]
            far=value(call('re4dc_view_far',bits(25000)))
            if far!=8000:raise RuntimeError('Early render distance cap mismatch '+str(far))
            uc.mem_write(scene+36+1024*4,struct.pack('<II',0,1))
            call('Re4Renderer_Draw',scene)
            if state['clear_color'][:3]!=[0,0,0]:raise RuntimeError('Authored black fog replaced by fallback color')
            state['distance_fixture']='PASS: early 8m cap, far clipping, 4-8m RGB fog, unchanged HUD/alpha and authored black fog'
        except (UcError,RuntimeError) as e:
            state['failure']=str(e)+' PC='+near(uc.reg_read(UC_ARM_REG_PC))
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k not in ('logs','vertex_crcs')},indent=2));return bool(state['failure'])
    if args.math_fixture:
        try:
            import math
            bits=lambda x:struct.unpack('<I',struct.pack('<f',x))[0]
            value=lambda x:struct.unpack('<f',struct.pack('<I',x))[0]
            state['math_results']={}
            for name,x,want in [('sqrtf',9,3),('sinf',0,0),('cosf',0,1),('tanf',0,0)]:
                got=value(call(name,bits(x)));state['math_results'][name]=got
                if not math.isfinite(got) or abs(got-want)>0.0001:raise RuntimeError('ARM math mismatch '+name)
            matrix=0x13010000;camera=matrix+256;up=camera+16;at=up+16
            uc.mem_write(camera,struct.pack('<3f',0,0,5));uc.mem_write(up,struct.pack('<3f',0,1,0));uc.mem_write(at,bytes(12))
            call('C_MTXLookAt',matrix,camera,up,at)
            state['look_at']=struct.unpack('<12f',bytes(uc.mem_read(matrix,48)))
            expected=(1,0,0,0,0,1,0,0,0,0,1,-5)
            if any(not math.isfinite(x) or abs(x-y)>0.0001 for x,y in zip(state['look_at'],expected)):raise RuntimeError('SDK look-at differs from known camera transform')
            call('C_MTXPerspective',matrix,bits(45),bits(4/3),bits(100),bits(1000000))
            state['projection']=struct.unpack('<16f',bytes(uc.mem_read(matrix,64)))
            if not all(math.isfinite(x) for x in state['look_at']+state['projection']):raise RuntimeError('Nonfinite SDK camera matrix')
        except (UcError,RuntimeError) as e:
            if not state['failure']:state['failure']=str(e)
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k!='logs'},indent=2))
        return bool(state['failure'])
    if args.sat_fixture:
        try:
            call('Re4Memory_SetImage',module_base,symbols['end'])
            base=call('Re4Memory_Alloc',256,32);owner=call('Re4Memory_Alloc',128,32)
            uc.mem_write(base+30,struct.pack('<H',1)) # inline child starts at +36
            uc.mem_write(base+32,struct.pack('<I',128))
            uc.mem_write(base+36+32,struct.pack('<I',64))
            fn=next(n for n in symbols if '4cSat9blockInitE' in n)
            expected=[base+128,base+100]
            actual=lambda:[struct.unpack('<I',bytes(uc.mem_read(base+off,4)))[0] for off in (32,68)]
            call(fn,owner,base);state['sat_links']=actual();state['sat_expected']=expected
            if actual()!=expected:raise RuntimeError('SAT sibling/child links stayed as file offsets')
            call(fn,owner,base)
            if actual()!=expected:raise RuntimeError('SAT links relocated twice')
            state['sat_fixture']='PASS: siblings, inline children and second initialization'
        except (UcError,RuntimeError) as e:
            if not state['failure']:state['failure']=str(e)
        state['gpu_emulated']=False
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k!='logs'},indent=2))
        return bool(state['failure'])
    if args.terminal_fixture:
        try:
            call('Re4Memory_SetImage',module_base,symbols['end']);call('Re4Kos_Init')
            message=0x13018000;uc.mem_write(message,b'FIXTURE: required resource unavailable\0')
            task=call('thd_create',0,symbols['re4dc_missing'],message)
            if not task:raise RuntimeError('Failure test task allocation failed')
            state['terminal_switches']=call('Re4Fibers_Pump',4)
            state['terminal_engine_state']=call('Re4Engine_State')
            if state['terminal_engine_state']!=0xffffffff:raise RuntimeError('Missing resource did not fail engine')
            state['terminal_host_returned']=True
        except (UcError,RuntimeError) as e:
            if not state['failure']:state['failure']=str(e)
        state['gpu_emulated']=False
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k!='logs'},indent=2))
        return bool(state['failure'])
    if args.movie_fixture:
        errors=[]
        try:
            call('Re4Memory_SetImage',module_base,symbols['end'])
            call('Re4Memory_Alloc',0x1350,32) # deliberately nonzero/non-8MiB-aligned base
            vram=call('Re4Memory_Alloc',8*1024*1024,32)
            uc.mem_write(symbols['re4dc_pvr_vram'],struct.pack('<I',vram))
            offset=0x20000;planes=0x13018000
            y=bytes(40+(x+2*r)%120 for r in range(16) for x in range(32))
            u=bytes(85+x for r in range(8) for x in range(16))
            v=bytes(140+r for r in range(8) for x in range(16))
            uc.mem_write(planes,y+u+v)
            if call('Re4Movie_TestUpload',vram+offset,planes)!=1:raise RuntimeError('Movie upload rejected test planes')
            expected=bytearray(512*16*2)
            for r in range(16):
                for x in range(0,32,2):
                    expected[r*1024+x*2:r*1024+x*2+4]=bytes([u[(r//2)*16+x//2],y[r*32+x],v[(r//2)*16+x//2],y[r*32+x+1]])
            actual=bytes(uc.mem_read(vram+offset,len(expected)))
            state['movie_yuv_matches']=actual==expected
            state['movie_macroblocks']=struct.unpack('<I',bytes(uc.mem_read(symbols['re4dc_pvr_regs']+0x150,4)))[0]
            if actual!=expected:errors.append('YUV written to wrong VRAM offset')
            # Isolate the ownership loop from decoder/I/O: modeled start and
            # finite decoder status sequence, real loop/thd_sleep/KOS/context.
            state['movie_iterations']=0
            for name in symbols:
                if '5startEjj' in name:install(name,lambda *_:ret(0))
            def iteration(*_):
                state['movie_iterations']+=1;ret(0 if state['movie_iterations']<24 else 1)
            install('_ZN12_GLOBAL__N_17iterateEPFvjEb',iteration)
            call('Re4Kos_Init')
            if call('Re4Movie_TestQueue')!=1:raise RuntimeError('Movie test task not queued')
            call('Re4Fibers_Pump',4)
            done=lambda:struct.unpack('<I',bytes(uc.mem_read(symbols['Re4Movie_TestDone'],4)))[0]
            state['movie_iterations_first_callback']=state['movie_iterations']
            if done() or not(0<state['movie_iterations']<24):errors.append('Movie loop did not return to host before completing')
            for step in range(40):
                if done():break
                state['now']+=17;call('Re4Fibers_Pump',4)
            if not done() or state['movie_iterations']!=24:errors.append('Movie did not resume to decoder EOF')
            state['movie_result']=struct.unpack('<I',bytes(uc.mem_read(symbols['Re4Movie_TestResult'],4)))[0]
            if state['movie_result']!=1:errors.append('Movie terminal status changed')
        except (UcError,RuntimeError) as e:errors.append(str(e))
        state['failure']='; '.join(errors) if errors else None
        state['gpu_emulated']=False
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k!='logs'},indent=2))
        return bool(errors)
    if args.renderer_fixture:
        try:
            call('Re4Memory_SetImage',module_base,symbols['end'])
            vram=call('Re4Memory_Alloc',8*1024*1024,32)
            uc.mem_write(symbols['re4dc_pvr_vram'],struct.pack('<I',vram))
            scene=0x13010000;stream=0x13012000
            ta=bytearray()
            for i in range(20):
                ta.extend(struct.pack('<8I',0x80000008,(6<<29)|((i&1)<<26),1<<20,5<<27,0,0,0,0))
                for j,(x,y,u,v) in enumerate([(10,10,0,0),(100,10,1,0),(10,100,0,1)]):
                    ta.extend(struct.pack('<I5fII',0xf0000000 if j==2 else 0xe0000000,x,y,1.0,u,v,0xffffffff,0))
            ta.extend(bytes(32));uc.mem_write(stream,bytes(ta))
            uc.mem_write(scene,struct.pack('<4I3f2I',stream,len(ta),640,480,0,0,0,2,128)+struct.pack('<1024I',*([0xf00f,0x0ff0]+[0]*1022))+bytes(524))
            call('Re4Renderer_Attach',0x13003000)
            timings=[]
            for frame in range(4):
                if frame==1:uc.mem_write(vram,b'\x11')
                if frame==2:uc.mem_write(scene+36+4,struct.pack('<I',0xff00))
                tick=time.monotonic();call('Re4Renderer_Draw',scene);timings.append(time.monotonic()-tick)
                expected=[1,2,3,3][frame]
                if state['texture_uploads']!=expected:raise RuntimeError('Texture invalidation/upload count: '+str(state['texture_uploads']))
            if args.renderer_fixture and len(set(state['upload_crcs']))!=3:raise RuntimeError('Changed VRAM/palette did not change uploaded pixels')
            if len(set(state['vertex_crcs']))!=1:raise RuntimeError('Repeated triangles changed vertex output')
            state['fixture']='PASS: 80 draws; one texture per scene; VRAM and palette changes observed'
            state['renderer_seconds']=timings
        except (UcError,RuntimeError) as e:state['failure']=str(e)
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k not in ('logs','vertex_crcs')},indent=2))
        return bool(state['failure'])
    if args.room_table:
        try:
            call('Re4Memory_SetImage',module_base,symbols['end'])
            table=call('Re4Memory_Alloc',128,16);obj=call('Re4Memory_Alloc',4,16)
            # One stage, one room record; three string offsets followed by data.
            uc.mem_write(table,struct.pack('<3I',1,8,1)+struct.pack('<HH4f3I',1,0x100,1,2,3,0.5,44,49,53)+b'room\0scr\0dev\0')
            ctor='_ZN8cRoomJmpC1EPv'
            call(ctor,obj,table)
            expected=(table+44,table+49,table+53)
            first=struct.unpack('<3I',bytes(uc.mem_read(table+32,12)))
            if first!=expected:raise RuntimeError('Room strings stayed as offsets: '+repr(first)+' expected '+repr(expected))
            call(ctor,obj,table)
            second=struct.unpack('<3I',bytes(uc.mem_read(table+32,12)))
            if second!=expected:raise RuntimeError('Room strings relocated twice')
            state['room_table']='PASS: offsets relocated, second construction preserved pointers'
        except (UcError,RuntimeError) as e:state['failure']=str(e)
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
        print(json.dumps({k:v for k,v in state.items() if k!='logs'},indent=2))
        return bool(state['failure'])
    started=time.monotonic()
    try:
        pack=0x13001000;pio=0x13002000
        uc.mem_write(pio,struct.pack('<III',0,package_size,0x14000100))
        result=call('Re4Pack_Open',pack,pio)
        if result:raise RuntimeError('Re4Pack_Open failed: '+cstr(pack+52))
        call('Re4FS_Bind',pack)
        if args.renderer:call('Re4Renderer_Attach',0x13003000)
        if call('Re4Engine_Start')!=1:raise RuntimeError('Engine did not queue')
        # ELF is linked at zero. Exclude NULL from native RAM tagging, as it is
        # excluded by the console's nonzero module load address too.
        if not module_base and 'image_lo' in symbols:uc.mem_write(symbols['image_lo'],struct.pack('<I',0x1000))
        for step in range(args.steps):
            state['step']=step
            state['now']+=17
            call('Re4PVR_Tick',state['now'])
            call('Re4Audio_Pump')
            call('Re4Fibers_Pump',4)
            if args.start:
                if args.room_start:
                    if state['room_main_ticks']>=args.gameplay_ticks and (not args.renderer or state.get('room_presented_frames',0)>0):break
                elif state['game_task']:
                    state.setdefault('game_step',step)
                    if step-state['game_step']>=60:break
            elif (state['draw_calls'] and state['texture_uploads']) if args.renderer else state['presented_transport']:break
        if not state['failure'] and (not state['presented_transport'] or (args.renderer and not(state['draw_calls'] and state['texture_uploads']))):state['failure']='No textured scene in step budget'
        if args.room_start and not state['failure'] and state['room_main_ticks']<args.gameplay_ticks:state['failure']='Room did not reach gameMainLoop'
        if args.start and not state['game_task'] and not state['failure']:state['failure']='Start did not reach GameTask'
    except (UcError,RuntimeError) as e:
        if not state['failure']:state['failure']=str(e)+' PC='+near(uc.reg_read(UC_ARM_REG_PC))+' LR='+near(uc.reg_read(UC_ARM_REG_LR))
        record('STOP: '+state['failure'])
    finally:
        state['elapsed_seconds']=time.monotonic()-started;state['gpu_emulated']=False
        state['pc']=near(uc.reg_read(UC_ARM_REG_PC));state['lr']=near(uc.reg_read(UC_ARM_REG_LR))
        (out/'report.json').write_text(json.dumps(state,indent=2));log.close();package.close()
    print(json.dumps({k:v for k,v in state.items() if k!='logs'},indent=2))
    return bool(state['failure'])
if __name__=='__main__':raise SystemExit(main())
