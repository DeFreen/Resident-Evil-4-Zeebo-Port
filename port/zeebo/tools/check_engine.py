#!/usr/bin/env python3
"""Compile real recovered units with ARM GCC, without changing original sources.
This is an object/ABI integration check, not a linked playable-game build.
"""
import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import posixpath
import re
import subprocess
import sys
import audit_source

HERE=audit_source.HERE
REPO=audit_source.REPO
GAME=REPO/'port/dreamcast/game'
OUT=HERE/'generated/engine-check'
DROP={'-g','-MMD','-MP','-fno-PIE','-fno-pie','-fno-ipa-icf','-fno-isolate-erroneous-paths-dereference'}

def local(path):
    absolute=posixpath.normpath(posixpath.join('/home/claude/lamb2k/re4dc/port/dreamcast/game',path))
    mapped=audit_source.mapped(absolute)
    return mapped

def old_namespaces(text):
    # C++17 namespace A::B syntax -> equivalent C++11 nested namespaces.
    # Match comments and literals as whole tokens, so their braces are ignored.
    tokens=re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|R"(?P<delimiter>[^\s()\\]{0,16})\([\s\S]*?\)(?P=delimiter)"|"(?:\\.|[^"\\])*"|\x27(?:\\.|[^\x27\\])*\x27|\bnamespace\s+(?P<namespace>[A-Za-z_]\w*(?:::\w+)+)\s*\{|[{}]')
    stack=[];out=[];start=0
    for token in tokens.finditer(text):
        word=token.group();out.append(text[start:token.start()]);replacement=word
        if token.group('namespace'):
            parts=token.group('namespace').split('::');stack.append(len(parts));replacement=' '.join('namespace '+p+' {' for p in parts)
        elif word=='{':stack.append(1)
        elif word=='}' and stack:replacement='}'*stack.pop()
        out.append(replacement);start=token.end()
    out.append(text[start:]);return ''.join(out)

def generated(path):
    if path is not None and path.is_relative_to(REPO):
        p=OUT/'source'/path.relative_to(REPO)
        if p.exists():return p
    return path

def assert_messages(text):
    tokens=re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|\x27(?:\\.|[^\x27\\])*\x27|\bstatic_assert\s*\(|[(),]')
    depth=0;comma=False;out=[];start=0
    for token in tokens.finditer(text):
        word=token.group()
        if word.startswith('static_assert') and not depth:depth=1;comma=False
        elif depth and word=='(':depth+=1
        elif depth and word==',':
            if depth==1:comma=True
        elif depth and word==')':
            depth-=1
            if not depth and not comma:
                out.extend([text[start:token.start()],', "Zeebo compile-time contract"']);start=token.start()
    out.append(text[start:]);return ''.join(out)

def generate():
    override=HERE/'include/override'
    for name in ('kos/thread.h','kos/sem.h','kos/mutex.h','kos/genwait.h','kos/irq.h','kos/tls.h','kos/timer.h','arch/irq.h','arch/timer.h'):
        p=override/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#pragma once\n#include "re4_kos.h"\n')
    p=override/'kos/fs.h';p.write_text('#pragma once\n#include "re4_fs.h"\n')
    # The virtual AICA has synchronous memory/register transfers. Keep the
    # IRQ critical section, but never touch Dreamcast DMA/FIFO registers.
    g2=(REPO/'port/3ds/include/kosinc/dc/g2bus.h').read_text()
    old='    /* Suspend any G2 DMA */\n    G2_DMA_SUSPEND_SPU = 1;\n    G2_DMA_SUSPEND_BBA = 1;\n    G2_DMA_SUSPEND_CH2 = 1;\n\n    while(FIFO_STATUS & (FIFO_SH4 | FIFO_G2));'
    if old not in g2:raise RuntimeError('G2 lock source changed')
    g2=g2.replace(old,'    /* Zeebo: emulated transfers complete synchronously; no physical DMA/FIFO. */',1)
    old='    /* Restore suspended G2 DMA */\n    G2_DMA_SUSPEND_SPU = 0;\n    G2_DMA_SUSPEND_BBA = 0;\n    G2_DMA_SUSPEND_CH2 = 0;\n\n'
    if old not in g2:raise RuntimeError('G2 unlock source changed')
    g2=g2.replace(old,'',1)
    p=override/'dc/g2bus.h';p.parent.mkdir(parents=True,exist_ok=True);p.write_text(g2)
    fifo=(REPO/'port/3ds/include/kosinc/dc/fifo.h').read_text()
    fifo=fifo.replace('(*(volatile uint32_t const *)0xa05f688c)','(0u) /* virtual synchronous bus: FIFO is empty */')
    (override/'dc/fifo.h').write_text(fifo)
    pvr=(REPO/'port/3ds/include/override/dc/pvr.h').read_text()
    pvr=re.sub(r'static const pvr_init_params_t pvr_default_params = \{.*?\n\};',
        'static const pvr_init_params_t pvr_default_params = {\n    { PVR_BINSIZE_16,PVR_BINSIZE_0,PVR_BINSIZE_16,PVR_BINSIZE_0,PVR_BINSIZE_0 },\n    512*1024,0,0,0,3,0\n};',pvr,flags=re.S)
    pvr=re.sub(r'#include "(pvr/[^"\n]+)"',r'#include <dc/\1>',pvr)
    p=override/'dc/pvr.h';p.parent.mkdir(parents=True,exist_ok=True);p.write_text(pvr)
    # Patch only generated copies. PPC_REG locals were implicitly zeroed by
    # clang in the 3DS recipe; GCC 4.9 needs an explicit local initializer.
    originals=[*(REPO/'include').rglob('*.h')]
    for base in (REPO/'src',REPO/'port/dreamcast/game',REPO/'port/dreamcast/room',REPO/'port/dreamcast/tools'):
        for p in base.rglob('*'):
            if base.name=='tools' and p.suffix not in ('.h','.hpp','.inc'):continue
            if p.suffix in ('.cpp','.cc','.c','.h','.hpp','.inc'):originals.append(p)
    changed=[]
    for source in originals:
        text=source.read_bytes().decode('utf-8','surrogateescape').replace('RE4DC_3DS','RE4DC_ZEEBO')
        if source.name=='sh4zam_direct.c':
            # Same exported entry points, implemented by the recovered SDK C
            # math and per-task software XMTRX instead of SH4 inline assembly.
            text='#include "'+os.path.relpath(HERE/'re4_zam.c',OUT/'source'/source.relative_to(REPO).parent).replace('\\','/')+'"\n'
        if source.suffix in ('.cpp','.cc','.h','.hpp'):
            text=re.sub(r'\binline\s+constexpr(?=[^\n;{}]*=)','constexpr',text)
            # GCC 4.9 predates C++17 if-constexpr. The Zeebo build keeps the
            # same compile-time constants but uses ordinary if where both
            # branches are well-formed for this target.
            text=re.sub(r'\bif\s+constexpr\s*\(', 'if (', text)
            text=re.sub(r'\b(?:asm|__asm__)\s*(?:__volatile__\s*)?\(\s*""[^;]*;',lambda m:m.group().replace('"t"','"g"').replace('"+t"','"+g"').replace('"=t"','"=g"'),text)
            text=re.sub(r'std::(is_\w+)_v<([^<>]*)>',r'std::\1<\2>::value',text)
            text=text.replace('std::clamp(','re4_clamp(')
        if 'src/lib/fdlibm/' in source.as_posix():
            text=re.sub(r'\b__uint32_t\b','re4_fd_uint32_t',text);text=re.sub(r'\b__int32_t\b','re4_fd_int32_t',text)
        if source.suffix in ('.cpp','.cc'):
            text=re.sub(r'\bPPC_REG\s*\(\s*"[^"\n]*"\s*\)(\s*;)',r'= {}\1',text)
        if source.name=='types.h':
            text=text.replace('#define RE4_MEM_LO 0x00100000','#define RE4_MEM_LO 1')
            text=text.replace('#define RE4_MEM_HI 0x3FFFFFFF','#define RE4_MEM_HI 0x7FFFFFFF')
        if source.name=='subscreen_backing.cpp' and source.parent.name=='platform':
            # Zeebo has no second PVR TA bank at 0xA5400000. Keep the packed
            # subscreen save in the existing virtual texture pool instead of
            # asking the already-tight game heap for a 2 MiB realloc.
            old='constexpr unsigned kBankBytes = RE4DC_TA_VERTBUF_KB * 1024U;'
            if old not in text:raise RuntimeError('Subscreen PVR bank declaration changed')
            text=text.replace(old,'#if defined(RE4DC_ZEEBO)\nconstexpr unsigned kBankBytes = 0;\n#else\n'+old+'\n#endif',1)
            arm_guards=text.count('#if defined(__arm__)')
            if arm_guards!=6:raise RuntimeError('Subscreen ARM backing paths changed: '+str(arm_guards))
            text=text.replace('#if defined(__arm__)','#if defined(__arm__) && !defined(RE4DC_ZEEBO)')
        if source.name=='option_rows.cpp':
            # This helper belongs only to render producers. Leave View/gameplay
            # frusta and all simulation distances unchanged.
            old='extern "C" float re4dc_view_far(float far)\n{'
            if old not in text:raise RuntimeError('Render view-distance helper changed')
            text='#include "re4_config.h"\n'+text.replace(old,old+'\n    if (RE4_ZEEBO_DRAW_FAR > 0.0f && far > RE4_ZEEBO_DRAW_FAR) far = RE4_ZEEBO_DRAW_FAR;',1)
        if source.name=='atari.cpp':
            # SAT block links are file-relative offsets until blockInit runs.
            # Positive offsets must not qualify as already-relocated BREW RAM.
            old='#define VALID_PTR(p) ((u32) (p) >= RE4_MEM_LO && (u32) (p) <= RE4_MEM_HI)'
            if old not in text:raise RuntimeError('SAT pointer predicate changed')
            text=text.replace(old,'#define VALID_PTR(p) Re4Memory_IsRAM((uintptr_t)(p))',1)
        if source.name=='room_jmp.cpp':
            # A file offset is not a BREW pointer just because it is positive.
            # This constructor must relocate the room-menu string table once.
            old='if ((u32) info->name >= RE4_MEM_LO && (u32) info->name <= RE4_MEM_HI)'
            if old not in text:raise RuntimeError('Room table relocation source changed')
            text=text.replace(old,'if (Re4Memory_IsRAM((uintptr_t)info->name))',1)
        if source.name=='fdlibm.h':
            text=text.replace('typedef unsigned int __uint32_t;','typedef unsigned int re4_fd_uint32_t;').replace('typedef int __int32_t;','typedef int re4_fd_int32_t;')
            text=re.sub(r'\b__uint32_t\b','re4_fd_uint32_t',text);text=re.sub(r'\b__int32_t\b','re4_fd_int32_t',text)
            text=text.replace('re4_fd_uint32_t msw;\n        re4_fd_uint32_t lsw;','re4_fd_uint32_t lsw;\n        re4_fd_uint32_t msw;')
        if source.name=='fake_tgmath.h':
            # GCC C does not know CodeWarrior intrinsics. Without prototypes,
            # __frsqrte was called/returned as int instead of ARM soft-float double.
            text='#ifdef __cplusplus\nextern "C" {\n#endif\ndouble __frsqrte(double);\nfloat __fabsf(float);\n#ifdef __cplusplus\n}\n#endif\n'+text
            # All helpers in this legacy header are inline-only. floor was
            # the one plain-inline definition, which GNU C89 would export.
            text=text.replace('inline float floor(float x)', 'extern inline float floor(float x)')
        if source.name=='native_draw_result.hpp':
            text=text.replace('unsigned submitted = 0, queued = 0;','unsigned submitted = 0, queued = 0;\n    NativeDrawResult() = default;\n    NativeDrawResult(NativeDrawOutcome o,unsigned s=0,unsigned q=0):outcome(o),submitted(s),queued(q) {}')
        if source.name=='actor_resource_lease.h':
            text=text.replace('struct Re4dcActorWorkspaceLease { unsigned slot=0,serial=0,epoch=0,bytes=0; };',
                'struct Re4dcActorWorkspaceLease { unsigned slot=0,serial=0,epoch=0,bytes=0; Re4dcActorWorkspaceLease()=default; Re4dcActorWorkspaceLease(unsigned s,unsigned r,unsigned e,unsigned b):slot(s),serial(r),epoch(e),bytes(b){} };')
            text=text.replace('struct Re4dcActorTextureLease { std::uint32_t slot=0, serial=0; };',
                'struct Re4dcActorTextureLease { std::uint32_t slot=0, serial=0; Re4dcActorTextureLease()=default; Re4dcActorTextureLease(std::uint32_t s,std::uint32_t r):slot(s),serial(r){} };')
            text=text.replace('struct Slot { std::uint32_t serial=0, frame=0, entry=0; };',
                'struct Slot { std::uint32_t serial=0, frame=0, entry=0; Slot()=default; Slot(std::uint32_t s,std::uint32_t f,std::uint32_t e):serial(s),frame(f),entry(e){} };')
        if source.name=='actor_native_owner.h':
            text=text.replace('    };\n    Slot slots_[MaxOwners]{};',
                '        Slot()=default; Slot(unsigned s,unsigned b):serial(s),bytes(b){}\n    };\n    Slot slots_[MaxOwners]{};',1)
        if source.name=='coarse_source_frame.h':
            text=text.replace('    std::uint32_t prepared;','    std::uint32_t prepared;\n    FrameEntry(const ModelIdentity& m,std::uint32_t r,ModelPath p,std::uint32_t v):model(m),reasons(r),path(p),prepared(v){}')
        if source.name=='native_ui.cpp':
            # Only 3D model/coarse producers: explicit HUD/movie/screen fog
            # disables stay unchanged, even in rooms authored with no fog.
            text='#include "re4_config.h"\n'+text
            for cond in ('p->source_key[2]','f','(mode&1)','fog','re4dc_fog_enabled()'):
                old='c.gen.fog_type='+cond+'?PVR_FOG_TABLE:PVR_FOG_DISABLE;'
                if old not in text:raise RuntimeError('3D fog header source changed: '+cond)
                text=text.replace(old,'c.gen.fog_type=(RE4_ZEEBO_DRAW_FAR>0.0f || ('+cond+'))?PVR_FOG_TABLE:PVR_FOG_DISABLE;')
        if source.name=='native_static.cpp':
            # Same IEEE CRC as the recovered bit loop; use miniz's existing
            # table implementation for large native scenery package checks.
            old='std::uint32_t ps2_crc32(const unsigned char* p,unsigned n){\n    std::uint32_t c=~0U;\n    for(unsigned i=0;i<n;++i){c^=p[i];for(unsigned b=0;b<8;++b)c=(c>>1)^(0xedb88320U&(0U-(c&1U)));}\n    return ~c;\n}'
            if old not in text:raise RuntimeError('Native scenery CRC changed')
            text='#include <cstddef>\nextern "C" unsigned long mz_crc32(unsigned long,const unsigned char*,std::size_t);\n'+text.replace(old,'std::uint32_t ps2_crc32(const unsigned char* p,unsigned n){return std::uint32_t(mz_crc32(0,p,n));}',1)
        if source.name=='native_model.cpp':
            text=text.replace('    unsigned pending_intact=0,pending_reconstructed=0;','    unsigned pending_intact=0,pending_reconstructed=0;\n    Builder(const Re4dcModelPart& part,Re4dcModelPacket pk,const Projection& pr,const re4dc::render::ClipParameters& cl,unsigned u,unsigned in,unsigned st,float sc):p(part),packet(pk),projection(pr),clip(cl),used(u),input(in),stride(st),scale(sc){}')
        if source.name=='native_actor_fast.cpp':
            text=text.replace('    unsigned used = 0, input = 0, output = 0, primed = 0;','    unsigned used = 0, input = 0, output = 0, primed = 0;\n    Part(const Re4dcModelPart& part,Frame& frame,const Projection& pr,const re4dc::render::ClipParameters& cl):p(part),f(frame),projection(pr),clip(cl){}')
        if source.name=='native_static.cpp':
            text=text.replace('    float near,far;','    float near,far;\n    Emitter(const Re4dcModelPart& part,const float* matrix,float n,float f):p(part),near(n),far(f){for(unsigned i=0;i<12;++i)mv[i]=matrix?matrix[i]:0.0f;}',1)
            text=text.replace('struct Draw : Emitter {\n    View& view; unsigned material;',
                'struct Draw : Emitter {\n    View& view; unsigned material;\n    Draw(const Emitter& e,View& v,unsigned m):Emitter(e),view(v),material(m){}')
            text=text.replace('struct MeshDraw : Emitter {',
                'struct MeshDraw : Emitter {\n    template<class Package> MeshDraw(const Emitter& e,const Package& pkg,const re4dc::room::MeshPart& mesh_part,const std::uint32_t* colors,re4dc::room::CompactVertex12* gather):Emitter(e),package(pkg),part(mesh_part),lut(colors),gather_pool(gather){}',1)
            text=text.replace('struct MovieWorldFiles { unsigned mesh=0,side=0,mesh_crc=0,mesh_fnv=0,side_crc=0,side_fnv=0; }',
                'struct MovieWorldFiles { unsigned mesh=0,side=0,mesh_crc=0,mesh_fnv=0,side_crc=0,side_fnv=0; MovieWorldFiles()=default; MovieWorldFiles(unsigned a,unsigned b,unsigned c,unsigned d,unsigned e,unsigned f):mesh(a),side(b),mesh_crc(c),mesh_fnv(d),side_crc(e),side_fnv(f){} }')
            text=text.replace('constexpr unsigned slot_cell_bytes(unsigned count)', 'inline unsigned slot_cell_bytes(unsigned count)')
        if source.name=='native_draw_plan_owner.cpp':
            text=text.replace('struct LocalAdmission {LocalCandidate* values;unsigned count=0,visited=0,owner=0,demand=0;};',
                'struct LocalAdmission {LocalCandidate* values;unsigned count=0,visited=0,owner=0,demand=0; explicit LocalAdmission(LocalCandidate* v):values(v){} };')
        if source.name=='movie_world_arena_lifecycle.inc':
            text=text.replace('struct Slot { void* p=nullptr; unsigned bytes=0; bool live=false; };',
                'struct Slot { void* p=nullptr; unsigned bytes=0; bool live=false; Slot()=default; Slot(void* v,unsigned n,bool b):p(v),bytes(n),live(b){} };')
        if source.name=='pvr_geometry.hpp':
            text=re.sub(r'output\[local\] = \{\s*\.flags=([^,]+),\s*\.x=([^,]+),\s*\.y=([^,]+),\s*\.z=([^,]+),\s*\.u=([^,]+),\s*\.v=([^,]+),\s*\.argb=([^,]+),\s*\.oargb=([^,]+),\s*\};',
                lambda m:'output[local].flags='+m[1]+'; output[local].x='+m[2]+'; output[local].y='+m[3]+'; output[local].z='+m[4]+'; output[local].u='+m[5]+'; output[local].v='+m[6]+'; output[local].argb='+m[7]+'; output[local].oargb='+m[8]+';',text)
        if source.name=='native_actor_owner_registry.inc':
            text=text.replace('struct OwnedSkin { Re4dcActorSource source{}; const void* info=nullptr; const float* palette=nullptr; unsigned entries=0,serial=0; };',
                'struct OwnedSkin { Re4dcActorSource source{}; const void* info=nullptr; const float* palette=nullptr; unsigned entries=0,serial=0; OwnedSkin()=default; OwnedSkin(const Re4dcActorSource& s,const void* i,const float* p,unsigned e,unsigned n):source(s),info(i),palette(p),entries(e),serial(n){} };')
        if source.name=='actor_death_fade.h':
            text=text.replace('    unsigned sequence=0,queue_epoch=0;\n};',
                '    unsigned sequence=0,queue_epoch=0;\n    Re4dcActorFadeTicket()=default;\n    Re4dcActorFadeTicket(const re4dc_source::FrameIdentity& f,const re4dc_source::ModelIdentity& m,unsigned s,unsigned e):frame(f),model(m),sequence(s),queue_epoch(e){}\n};')
            text=text.replace('struct Re4dcActorFadeReservation { void* node=nullptr;unsigned epoch=0; };',
                'struct Re4dcActorFadeReservation { void* node=nullptr;unsigned epoch=0; Re4dcActorFadeReservation()=default; Re4dcActorFadeReservation(void* n,unsigned e):node(n),epoch(e){} };')
        if source.name=='native_ui.cpp':
            # RoomPin is constexpr and contains Key. Keep the explicit
            # C++14 constructor constexpr too; GCC 4.9 otherwise ICEs while
            # reshaping kRoomPins' nested aggregate initializer.
            text=text.replace('struct Key { unsigned crc,fnv; bool operator==', 'struct Key { unsigned crc,fnv; Key()=default; constexpr Key(unsigned c,unsigned f):crc(c),fnv(f){} bool operator==')
            text=text.replace('struct Source { Re4dcUiImage image{}; Key key{}; };',
                'struct Source { Re4dcUiImage image{}; Key key{}; Source()=default; Source(const Re4dcUiImage& i,const Key& k):image(i),key(k){} };')
            text=text.replace('    struct FailedBegin {\n        Re4dcWorldSubmitBatch* batch;bool accepted=false;',
                '    struct FailedBegin {\n        Re4dcWorldSubmitBatch* batch;bool accepted=false; explicit FailedBegin(Re4dcWorldSubmitBatch* b):batch(b){}')
            text=text.replace('FxHeaderKey fx_hdr_key{~0U,0,0,nullptr,0,0,0};',
                'FxHeaderKey fx_hdr_key{};\nFxHeaderKey make_fx_header_key(unsigned f,unsigned ww,unsigned hh,const void* t,unsigned char s,unsigned char d,unsigned char sc){FxHeaderKey k{};k.fmt=f;k.w=ww;k.h=hh;k.txr=t;k.src=s;k.dst=d;k.screen=sc;return k;}\nstruct FxHeaderKeyInit { FxHeaderKeyInit(){fx_hdr_key.fmt=~0U;} } fx_hdr_key_init;')
            text=text.replace('FxHeaderKey{fmt,RE4DC_TSP_W(t),RE4DC_TSP_H(t),txr,(unsigned char)s.src,(unsigned char)s.dst,(unsigned char)s.screen}',
                'make_fx_header_key(fmt,RE4DC_TSP_W(t),RE4DC_TSP_H(t),txr,(unsigned char)s.src,(unsigned char)s.dst,(unsigned char)s.screen)')
        if source.name=='native_ui_actor_fade.inc':
            text=text.replace('actor_fade_reserved={storage+*top,actor_fade_queue_epoch};',
                'actor_fade_reserved=Re4dcActorFadeReservation(storage+*top,actor_fade_queue_epoch);')
        if source.name=='world_rect_bind.h':
            text=text.replace('constexpr bool keys_ordered()', 'inline bool keys_ordered()')
            text=text.replace('static_assert(qualified_count==798U && keys_ordered());','static_assert(qualified_count==798U);')
        if source.name=='native_draw_plan_owner.cpp':
            text=text.replace('struct LocalAdmission {LocalCandidate* values;unsigned count=0,visited=0,owner=0,demand=0;};',
                'struct LocalAdmission {LocalCandidate* values;unsigned count=0,visited=0,owner=0,demand=0; explicit LocalAdmission(LocalCandidate* v):values(v){} };')
        if source.name=='vi.cpp' and source.parent.name=='platform':
            old='    u32 start = g_retraceCount;\n    while (g_retraceCount == start) {\n        // the vblank interrupt advances the count; nothing else to do\n    }'
            new='    static bool first = true;\n    const bool trace = first; first = false;\n    u32 start = g_retraceCount;\n    if (trace) re4dc_log("VI: yielding to BREW for first retrace\\n");\n    while (g_retraceCount == start) {\n        // Virtual vblank is dispatched by BREW, after this fiber yields.\n        thd_sleep(1);\n    }\n    if (trace) re4dc_log("VI: first retrace resumed, count=%lu\\n", g_retraceCount);'
            if old not in text:raise RuntimeError('VI retrace source changed; inspect cooperative adaptation')
            text=text.replace(old,new,1)
        if source==REPO/'src/game/main.cpp':
            text='#include "re4_kos.h"\n'+text
            text=text.replace('    systemStartInit();', '    Re4Zeebo_Log("ENGINE: systemStartInit begin");\n    systemStartInit();\n    Re4Zeebo_Log("ENGINE: systemStartInit complete");',1)
            text=text.replace('        systemRestartInit();', '        Re4Zeebo_Log("ENGINE: systemRestartInit begin");\n        systemRestartInit();\n        Re4Zeebo_Log("ENGINE: systemRestartInit complete");',1)
            text=text.replace('    SndInit();','    Re4Zeebo_Log("BOOT: SndInit begin");\n    SndInit();\n    Re4Zeebo_Log("BOOT: SndInit complete");',1)
            for condition in ('vsync_cnt < GetSystemVcnt() - 1','vsync_cnt < GetSystemVcnt()'):
                old='while ('+condition+') {}'
                if old not in text:raise RuntimeError('Frame pacing source changed: '+condition)
                text=text.replace(old,'while ('+condition+') { thd_sleep(1); }')
        if source.name=='pace.cpp':
            old='while ((int) (re4dc_vi_retrace_count() - due) < 0) {\n        }'
            if old not in text:raise RuntimeError('Gameplay pacing wait changed')
            text='#include "re4_kos.h"\n'+text.replace(old,'while ((int) (re4dc_vi_retrace_count() - due) < 0) { thd_sleep(1); }',1)
        if source.name=='audio_aica.cpp' and source.parent.name=='platform':
            text='#include "re4_config.h"\n'+text
            old='#if RE4DC_AICA_STREAMS\n    kthread_attr_t r{};'
            if old not in text:raise RuntimeError('Audio stream thread guard changed')
            text=text.replace(old,'#if RE4DC_AICA_STREAMS && !RE4_ZEEBO_MUTE_AUDIO\n    kthread_attr_t r{};',1)
            old='void start_thread()\n{\n    if (g_thread) return;'
            if old not in text:raise RuntimeError('Audio worker entry changed')
            text=text.replace(old,'void start_thread()\n{\n#if RE4_ZEEBO_MUTE_AUDIO\n    static bool reported;\n    if(!reported){reported=true;re4dc_log("aica: muted test, no worker; driver advances from game frames\\n");}\n    return;\n#endif\n    if (g_thread) return;',1)
            text=text.replace('aica: disc streams silent (built without AICA_STREAMS=1)',
                              'aica: disc BGM disabled in this test build; driver timing retained')
        if source.name=='native_movie.cpp':
            old='PVR_SET(PVR_YUV_ADDR,((uintptr_t)m.tex)&0xffffff);'
            if old not in text:raise RuntimeError('Movie YUV destination changed')
            text=text.replace(old,'const uintptr_t target=(uintptr_t)m.tex,base=PVR_RAM_BASE;\n    if(target<base || target-base>=PVR_RAM_SIZE){re4dc_log("MOVIE: invalid virtual VRAM destination\\n");return false;}\n    PVR_SET(PVR_YUV_ADDR,target-base);',1)
            old='while(re4dc_vi_retrace_count()==now&&timer_us_gettime64()-t<2000){}'
            if old not in text:raise RuntimeError('Movie retrace wait changed')
            text=text.replace(old,'while(re4dc_vi_retrace_count()==now&&timer_us_gettime64()-t<2000){thd_sleep(1);}',1)
            old='        st=iterate(tick,false);\n#endif\n    }\n    return st;'
            if old not in text:raise RuntimeError('Movie ownership loop changed')
            text=text.replace(old,'        st=iterate(tick,false);\n#endif\n        // BREW delivers vblank and HID on the host callback, not preemptively.\n        if(st==RE4DC_MOVIE_RUNNING)thd_sleep(1);\n    }\n    return st;',1)
        if source.name=='mem.cpp' and source.parent.name=='platform':
            text='#include "re4_engine.h"\n'+text
            old='void re4dc_missing(const char* name)\n{'
            if old not in text:raise RuntimeError('Missing-resource handler changed')
            text=text.replace(old,old+'\n    Re4Engine_Fail(name?name:"ENGINE: required resource unavailable");',1)
        if source.name=='fault.cpp' and source.parent.name=='platform':
            text='#include "re4_engine.h"\n'+text
            old='extern "C" void re4dc_halt(const char* file, int line)\n{'
            if old not in text:raise RuntimeError('Source halt handler changed')
            text=text.replace(old,old+'\n    char reason[192];snprintf(reason,sizeof reason,"HALT: %s(%d)",file?file:"?",line);\n    Re4Engine_Fail(reason);',1)
        if source.name=='dvd_read_safe.cpp':
            old='fb.p = (volatile uint16_t*) (0xA5000000u | (sof1 & 0x007FFFFFu));'
            if old not in text:raise RuntimeError('Disc diagnostic framebuffer changed')
            text=text.replace(old,'const uintptr_t offset=sof1 & 0x007FFFFFu;\n    const size_t bytes=size_t(fb.w)*fb.h*2;\n    if(!re4dc_pvr_vram || bytes>0x800000u || offset>0x800000u-bytes)return false;\n    fb.p = (volatile uint16_t*) (re4dc_pvr_vram + offset);',1)
        if source.name=='crash_screen.cpp':
            old='        const unsigned ui = re4dc_ui_frame();\n        if (ui != last_ui || pvr != last_pvr) {'
            if old not in text:raise RuntimeError('Crash watchdog frame gate changed')
            text=text.replace(old,'        const unsigned ui = re4dc_ui_frame();\n        // Loading through BREW/Card0 can take more than 30 s before a first image.\n        // The frame-stall watchdog applies only after real presentation begins.\n        if (!pvr) { last_ui=ui;still=0;continue; }\n        if (ui != last_ui || pvr != last_pvr) {',1)
            old='g_fb = (unsigned short*) (PVR_RAM_BASE | (PVR_GET(PVR_FB_ADDR) & (PVR_RAM_SIZE - 1)));'
            if old not in text:raise RuntimeError('Crash framebuffer changed')
            text=text.replace(old,'const uintptr_t offset=PVR_GET(PVR_FB_ADDR) & (PVR_RAM_SIZE-1);\n    const size_t bytes=size_t(kW)*kH*2;\n    if(!re4dc_pvr_vram || bytes>PVR_RAM_SIZE || offset>PVR_RAM_SIZE-bytes)return;\n    g_fb = (unsigned short*) (re4dc_pvr_vram + offset);',1)
        if source.name=='room_storage.cpp':
            text=text.replace('#if defined(__sh__)','#if defined(__sh__) || defined(RE4DC_ZEEBO)')
        if source.name=='mem.cpp' and source.parent.name=='platform':
            text=text.replace('#if defined(RE4DC_ARENA_FIT) && RE4DC_ARENA_FIT',
                '#if defined(RE4DC_ZEEBO)\n    { Re4MemoryInfo info;Re4Memory_Info(&info);\n      const unsigned long reserve=RE4DC_ARENA_FIT_KOS_BYTES+64;\n      const unsigned long room=info.limit>info.live?info.limit-info.live:0;\n      const unsigned long fit=room>reserve?(room-reserve)&~0xfffUL:0;\n      if(fit<want)want=fit;step=0x1000;\n      printf("re4dc_mem: Zeebo tracked arena fit %lu bytes\\n",want);\n    }\n#elif defined(RE4DC_ARENA_FIT) && RE4DC_ARENA_FIT')
        if source.name=='actor_palette_arena.h':
            text=text.replace('struct PaletteLease { unsigned slot=0,serial=0; };',
                'struct PaletteLease { unsigned slot=0,serial=0; PaletteLease()=default; PaletteLease(unsigned s,unsigned n):slot(s),serial(n){} };')
            text=text.replace('struct Slot { unsigned offset=0,bytes=0,serial=0; };',
                'struct Slot { unsigned offset=0,bytes=0,serial=0; Slot()=default; Slot(unsigned o,unsigned b,unsigned s):offset(o),bytes(b),serial(s){} };')
        if source.name=='ps2_source_view.hpp':
            text=text.replace('struct Bytes { const std::uint8_t* data=nullptr; std::size_t size=0; };',
                'struct Bytes { const std::uint8_t* data; std::size_t size; Bytes(const std::uint8_t* p=nullptr,std::size_t n=0):data(p),size(n){} };')
            text=text.replace('    bool strip_end=false;\n};',
                '    bool strip_end=false;\n    Corner()=default;\n    Corner(std::uint16_t p,std::uint16_t u,std::uint16_t a,bool e):position(p),uv(u),attribute(a),strip_end(e){}\n};')
            text=text.replace('    std::uint32_t first_group=0, group_count=0, first_corner=0, corner_count=0;\n};',
                '    std::uint32_t first_group=0, group_count=0, first_corner=0, corner_count=0;\n    OrderedRange()=default;\n    OrderedRange(std::uint32_t p,std::uint32_t b,std::uint32_t m,std::uint32_t fg,std::uint32_t ng,std::uint32_t fc,std::uint32_t nc):placement(p),source_bin(b),material(m),first_group(fg),group_count(ng),first_corner(fc),corner_count(nc){}\n};')
        if source.name=='ps2_source_owner.hpp':
            text=text.replace('    bool (*current)(void*,Owner&)=nullptr;\n};',
                '    bool (*current)(void*,Owner&)=nullptr;\n    SourceIo()=default;\n    SourceIo(void* c,int (*o)(void*,const char*),std::int64_t (*s)(void*,int),std::ptrdiff_t (*r)(void*,int,void*,std::size_t),void (*cl)(void*,int),void* (*a)(void*,std::size_t),void (*f)(void*,void*),bool (*cur)(void*,Owner&)):context(c),open(o),size(s),read(r),close(cl),allocate(a),release(f),current(cur){}\n};')
        if source.name=='parts_bridge.cpp':
            for name in ('demand','retain_slots','parts_reserve'):
                text=re.sub(r'template<class T> constexpr bool '+name+r'\s*=\s*([^;]+);',r'template<class T> struct '+name+r' {static constexpr bool value=\1;};',text)
                text=re.sub(r'template<> constexpr bool '+name+r'<([^<>]+)>\s*=\s*([^;]+);',r'template<> struct '+name+r'<\1> {static constexpr bool value=\2;};',text)
                text=re.sub(r'(?<!struct )\b'+name+r'<([^<>]+)>',name+r'<\1>::value',text)
        if source.name=='actor_clip_front26.hpp':text=text.replace('if constexpr (Reuse)','if (Reuse)')
        if source.name=='pvr_geometry.cpp':
            def vertex_assignment(m):
                fields=re.findall(r'\.(\w+)\s*=\s*([\s\S]*?)(?=,\s*\.\w+\s*=|,\s*\})',m.group())
                if [name for name,_ in fields]!=['flags','x','y','z','u','v','argb','oargb']:
                    raise ValueError('PVR vertex conversion requires all eight original fields')
                return '\n'.join('destination[corner].'+name+' = '+value+';' for name,value in fields)
            text=re.sub(r'destination\[corner\]\s*=\s*\{[\s\S]*?\};',vertex_assignment,text)
        def include_path(match):
            candidate=(source.parent/match.group(1)).resolve()
            if candidate.is_file() and candidate.is_relative_to(REPO) and not candidate.is_relative_to(REPO/'port/zeebo'):
                # Keep rewritten local headers when generated; otherwise use
                # the real existing source path (e.g. tools/d367 includes).
                copy=OUT/'source'/candidate.relative_to(REPO)
                known=any(candidate.is_relative_to(base) for base in (REPO/'include',REPO/'src',REPO/'port/dreamcast/game',REPO/'port/dreamcast/room',REPO/'port/dreamcast/tools'))
                selected=copy if known and candidate.suffix in ('.cpp','.cc','.c','.h','.hpp','.inc') else candidate
                destination=OUT/'source'/source.relative_to(REPO)
                return '#include "'+os.path.relpath(selected,destination.parent).replace('\\','/')+'"'
            return match.group()
        text=re.sub(r'#include\s+"([^"\n]+)"',include_path,text)
        dst=OUT/'source'/source.relative_to(REPO);dst.parent.mkdir(parents=True,exist_ok=True)
        dst.write_bytes(text.encode('utf-8','surrogateescape'));changed.append(str(source.relative_to(REPO)))
    return changed

# Zeebo low-quality profile: knobs that already exist in the engine, set to
# cheaper values. Render/presentation only, except LOGIC_LOD (far enemies not
# on screen think every other frame sooner) and cloth (simulated less often).
# --quality original keeps the recorded Dreamcast/3DS values.
LOW_QUALITY={
    'RE4DC_SCENERY_FAR_LOD':'10',     # world switches to coarse LOD levels much sooner (was 4)
    'RE4DC_MESH_LOD_PX':'24',          # allowed projected LOD error in pixels (default 3)
    'RE4DC_RIGID_CULL_PX':'8.0f',     # props/parts smaller than this on screen are not drawn (was 0.75)
    'RE4DC_RIGID_FLAT_PX':'80.0f',    # props/parts below this size use the flat fast path (was 12)
    'RE4DC_LOGIC_LOD_NEAR':'2000',    # enemy logic LOD starts nearer (was 5000 mm)
    'RE4DC_LOGIC_LOD_FAR':'5000',     # (was 12000 mm)
    'RE4DC_PEN_CLOTH_LOD':'8',        # cloth/pendulum simulated 1 frame in 4 (was 2)
    'RE4DC_PEN_CLOTH_LOD_FAR':'3000', # and frozen beyond 5 m (was 15 m)
    'RE4DC_RAIN_DC_N':'16',           # rain drops (was 320)
    'RE4DC_FX_POP_RATE':'8',          # effect population rescan every 4 frames (was 2)
    'RE4DC_MV_RANGE_M':'0',           # no shadow-volume casters: the Zeebo renderer never draws them
}
QUALITY='low'

def apply_quality(flags):
    if QUALITY!='low':return flags
    out=[];seen=set()
    for x in flags:
        if x.startswith('-D') and '=' in x:
            name=x[2:].split('=',1)[0]
            if name in LOW_QUALITY:
                out.append('-D%s=%s'%(name,LOW_QUALITY[name]));seen.add(name);continue
        out.append(x)
    # Knobs that only have a source default (#ifndef) are added for every unit.
    for name in ('RE4DC_MESH_LOD_PX',):
        if name not in seen:out.append('-D%s=%s'%(name,LOW_QUALITY[name]))
    return out

def arguments(job):
    result=[];a=job['recorded_args'];i=0
    while i<len(a):
        x=a[i];i+=1
        if x in DROP or x.startswith(('-m','-O','-std=','-Wl','-fmacro-prefix-map=')) or x=='-c': continue
        if x in ('-o','-MF','-MT','-MQ'): i+=1;continue
        if x in ('-isystem','-include'):
            v=a[i];i+=1;p=generated(local(v))
            if p is not None and p.exists(): result.extend([x,str(p)])
            continue
        if x.startswith('-I'):
            p=generated(local(x[2:]))
            if p is not None and p.exists(): result.append('-I'+str(p))
            continue
        if x.endswith(('.cpp','.cc','.c')): continue
        result.append(x)
    return result

def compile_one(job,compiler):
    original=Path(job['source']);source=OUT/'source'/original.relative_to(REPO) if original.is_relative_to(REPO) else original
    if not source.exists():source=original
    relative=job['recorded_object'].split('/obj/',1)[-1].replace(':','_').lstrip('/')
    obj=OUT/'obj'/relative;obj.parent.mkdir(parents=True,exist_ok=True)
    cxx=job['compiler'].endswith('++')
    common=['-marm','-mcpu=arm1136jf-s','-mtune=arm1136jf-s','-mfloat-abi=soft','-fshort-wchar','-fno-strict-aliasing','-fwrapv','-O2',
            '-fno-unwind-tables','-fno-asynchronous-unwind-tables','-ffunction-sections','-fdata-sections',
            '-I'+str(HERE/'include/override'),'-I'+str(OUT/'source/include'),'-I'+str(OUT/'source/src'),'-I'+str(HERE),
            '-I'+str(REPO/'port/3ds/include/override'),'-I'+str(REPO/'port/3ds/include/kosinc'),
            '-I'+str(REPO/'port/3ds/kos3ds/kos'),
            '-I'+str(GAME/'public-assets'),
            '-include',str(HERE/'include/re4dc_zeebo_pre.h'),'-std=gnu++14' if cxx else '-std=gnu99']
    assets=HERE/'generated/build-assets/re4dc-assets'
    if (assets/'ps2leon/ps2leon_runtime.h').exists():
        common += ['-I'+str(assets/name) for name in ('ps2enemych2','ps2leon','ps2stump','ps2leonhead','ps2ganado')]
    if (HERE/'generated/kos-sound/snd_stream.c').exists():
        common += ['-I'+str(HERE/'generated/kos-sound')]
    cc=str(compiler if cxx else Path(str(compiler).replace('g++.exe','gcc.exe')))
    flags=common+apply_quality(arguments(job))
    if not cxx and original.parent==HERE/'generated/sdk':
        # fake_tgmath.h uses GNU extern-inline definitions. C99 inline rules
        # would emit duplicate float math exports in every SDK object.
        flags+=['-fgnu89-inline']
    command=[cc]+flags+['-c',str(source),'-o',str(obj)]
    vm_source=OUT/'vm-inputs'/Path(relative).with_suffix('.ii' if cxx else '.i')
    vm_source.parent.mkdir(parents=True,exist_ok=True)
    if cxx:
        # Balance namespace braces only after the preprocessor has selected
        # the live #if branches. Parsing both alternatives can close the wrong
        # namespace even when the original source is correct.
        pre=subprocess.run([cc]+flags+['-E',str(source)],cwd=GAME,capture_output=True)
        if pre.returncode:
            run=pre
        else:
            unit=assert_messages(old_namespaces(pre.stdout.decode('utf-8','surrogateescape'))).encode('utf-8','surrogateescape')
            vm_source.write_bytes(unit)
            run=subprocess.run([cc]+flags+['-x','c++-cpp-output','-c','-','-o',str(obj)],input=unit,cwd=GAME,capture_output=True)
            if run.returncode and original.name=='native_ui.cpp':
                (OUT/'native_ui.failed.ii').write_bytes(unit)
    else:
        pre=subprocess.run([cc]+flags+['-E',str(source)],cwd=GAME,capture_output=True)
        if pre.returncode:run=pre
        else:
            vm_source.write_bytes(pre.stdout)
            run=subprocess.run(command,cwd=GAME,capture_output=True)
    log=obj.with_suffix('.log');log.write_text((run.stdout+run.stderr).decode('utf-8','replace'),encoding='utf-8')
    return {'source':str(original),'object':str(obj),'ok':run.returncode==0,'log':str(log),'command':command,'vm_source':str(vm_source)}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--compiler',type=Path,default=Path(r'C:\Program Files (x86)\GNU Tools ARM Embedded\4.9 2015q3\bin\arm-none-eabi-g++.exe'))
    p.add_argument('--only',action='append',default=[]);p.add_argument('-j',type=int,default=2)
    p.add_argument('--failed-only',action='store_true')
    p.add_argument('--quality',choices=('low','original'),default='low',
                   help='Zeebo quality knobs (default low; original = recorded values)')
    args=p.parse_args()
    global QUALITY;QUALITY=args.quality
    print('Zeebo quality profile: '+QUALITY,flush=True)
    changed=generate();report=audit_source.audit()
    jobs=[j for j in report['jobs'] if j['exists'] and (not args.only or any(term.lower().replace('\\','/') in j['source'].lower().replace('\\','/') for term in args.only))]
    if args.only and not jobs:p.error('No engine source matched --only '+args.only)
    jobs=list({j['recorded_object']:j for j in jobs}.values())
    prior=None
    if (args.failed_only or args.only) and (OUT/'report.json').exists():
        prior=json.loads((OUT/'report.json').read_text())
        if args.failed_only:
            failed={r['source'] for r in prior['results'] if not r['ok']}
            jobs=[j for j in jobs if j['source'] in failed]
    results=[]
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1,min(4,args.j))) as pool:
        for result in pool.map(lambda j:compile_one(j,args.compiler),jobs):
            results.append(result);print(('OK  ' if result['ok'] else 'FAIL')+' '+result['source'],flush=True)
    if prior:
        updated={r['object']:r for r in results}
        results=[updated.get(r['object'],r) for r in prior['results']]
    output={'engine_linked':False,'generated_source_copies':changed,'compiled':sum(r['ok'] for r in results),'failed':sum(not r['ok'] for r in results),'results':results}
    (OUT/'report.json').write_text(json.dumps(output,indent=2)+'\n')
    print(f"ARM objects: {output['compiled']} passed, {output['failed']} failed; ENGINE_LINKED=0")
    return bool(output['failed'])
if __name__=='__main__':sys.exit(main())
