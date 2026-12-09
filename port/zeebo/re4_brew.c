#include "AEEAppGen.h"
#include "AEEModGen.h"
#include "AEEShell.h"
#include "AEEStdLib.h"
#include "AEEFile.h"
#include "AEEVCodes.h"
#include "re4_zeebo.bid"
#include "re4_input.h"
#include "re4_package.h"
#include "re4_fibers.h"
#include "re4_memory.h"
#include "re4_validation.h"
#include "re4_engine.h"
#include "re4_gles.h"
#include "re4_pvr.h"
#include "re4_renderer.h"
#include "re4_platform.h"
#include "re4_fs.h"
#include "re4_kos.h"
#include "re4_config.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

typedef struct Re4App {
    AEEApplet applet;
    IShell *shell;
    IDisplay *display;
    IFileMgr *files;
    IFile *package;
    Re4GLES gfx;
    Re4Pack pack;
    boolean running, suspended, home_down, home_armed, home_press;
    uint32 last_home, last_ui, ticks, fiber_count;
    uint32 input_changes, last_buttons;
    int stage;
    boolean gfx_ready;
    char status[128];
} Re4App;
static Re4App *sApp;

uint32_t Re4Zeebo_Milliseconds(void) { return (uint32_t)GETUPTIMEMS(); }
void *Re4Zeebo_RawAlloc(size_t bytes) { return MALLOC(bytes ? bytes : 1); }
void Re4Zeebo_RawFree(void *ptr) { if (ptr) FREE(ptr); }
void *Re4Zeebo_Alloc(size_t bytes) { return Re4Memory_Alloc(bytes,16); }
void Re4Zeebo_Free(void *ptr) { Re4Memory_Free(ptr); }
void Re4Zeebo_Log(const char *text) {
    IFile *log;static uint32 last_yield;static unsigned lines;
    char stamp[32];
    /* Per-frame diagnostics cost a synchronous Card0 open/write/close each.
       Preserve transitions, loading, errors and the Zeebo PERF summary. */
    static const char *const noisy[]={"PACE vmu ","vblank ","VALIDATION ",
        "INVISPCO t=","native plan admission: frame=","native UI order: frame=",
        "native stream: frame=","us=", "native pipeline: frame=","native direct: frame=",
        "native model DIAGNOSTIC: frame=","native model rejection:","native model alpha:",
        "native UI: frame=","native UI VRAM: frame=","native UI frag window:",
        "native effect sprites: frame=","native effect guard: frame=","native UI handles: frame=",
        "native model DIAGNOSTIC boundary: frame=","pad 0: real buttons ",
        "aica: t=","aica: str wall=","aica: steps=","aica: se="};
    unsigned i;
    if(text)for(i=0;i<sizeof noisy/sizeof noisy[0];++i)
        if(!strncmp(text,noisy[i],strlen(noisy[i])))return;
    /* Every line is a synchronous Card0 open/write/close. Once the first real
       scene is presented, gameplay logs thousands of texture-load lines; keep
       only the PERF summary, PACE windows and failures. */
#if RE4_ZEEBO_LOG_QUIET
    if(text && Re4Renderer_Frames()) {
        if(strncmp(text,"PERF:",5) && strncmp(text,"PACE t=",7) &&
           !strstr(text,"fail") && !strstr(text,"FAIL") && !strstr(text,"error") && !strstr(text,"ERROR") &&
           !strstr(text,"halt") && !strstr(text,"fault") && !strstr(text,"FAULT") && !strstr(text,"crash") && !strstr(text,"CRASH"))
            return;
    }
#endif
    if (!sApp || !sApp->files || !text) return;
    IFILEMGR_MkDir(sApp->files,"fs:/card0/log");
    log=IFILEMGR_OpenFile(sApp->files,RE4_ZEEBO_LOG,_OFM_APPEND);
    if (!log) log=IFILEMGR_OpenFile(sApp->files,RE4_ZEEBO_LOG,_OFM_CREATE);
    if (log) {
        snprintf(stamp,sizeof stamp,"[%lu ms] ",(unsigned long)GETUPTIMEMS());
        IFILE_Write(log,stamp,STRLEN(stamp));IFILE_Write(log,text,STRLEN(text));
        IFILE_Write(log,"\r\n",2);IFILE_Release(log);
    }
    /* KOS was preemptive. Long diagnostic loops must return to BREW too.
       Do so only after closing the file and outside IRQ/critical sections. */
    if(Re4Kos_CanYield() && (++lines>=8 || (uint32)(GETUPTIMEMS()-last_yield)>=8)) {
        lines=0;last_yield=GETUPTIMEMS();thd_sleep(1);
    }
}
static void status(Re4App *a,const char *text) {
    STRLCPY(a->status,text,sizeof(a->status));Re4Zeebo_Log(text);
}
static void line(Re4App *a,int y,const char *text) {
    AECHAR wide[192];STRTOWSTR(text,wide,sizeof(wide));
    IDISPLAY_DrawText(a->display,AEE_FONT_NORMAL,wide,-1,24,y,NULL,0);
}
static void draw(Re4App *a) {
    if(Re4Engine_State()==RE4_ENGINE_RUNNING && Re4Renderer_Frames())return;
    char info[192];
    IDISPLAY_SetColor(a->display,CLR_USER_BACKGROUND,MAKE_RGB(12,20,28));
    IDISPLAY_SetColor(a->display,CLR_USER_TEXT,MAKE_RGB(230,238,240));
    IDISPLAY_ClearScreen(a->display);
    line(a,25,"RE4 Zeebo");
    #if RE4DC_ENGINE_LINKED
    line(a,60,"Inicializando RE4...");
    #else
    line(a,60,"Motor do RE4 ainda nao ligado neste build.");
    #endif
    line(a,100,a->status);
    snprintf(info,sizeof(info),"RAM alvo: 32 MiB | tarefas: %lu | entradas: %lu",
             (unsigned long)a->fiber_count,(unsigned long)a->input_changes);
    line(a,150,info);
    snprintf(info,sizeof(info),"Pacote: %lu arquivos | indice: %lu KiB",
             (unsigned long)a->pack.files,(unsigned long)(a->pack.index_bytes/1024));
    line(a,185,info);
    line(a,230,"HOME: START | HOME duas vezes: sair");
    line(a,270,"Log: fs:/card0/log/re4_zeebo.log");
    IDISPLAY_Update(a->display);
}
static int read_at(void *context,uint32_t offset,void *out,uint32_t bytes) {
    IFile *file=(IFile *)context;
    uint32_t done=0;
    if (offset>0x7fffffffu || bytes>0x7fffffffu-offset) return -1;
    if (IFILE_Seek(file,_SEEK_START,(int32)offset)!=SUCCESS) return -1;
    while (done<bytes) {
        uint32_t count=bytes-done;
        int n;
        if (count>65536u) count=65536u;
        n=IFILE_Read(file,(uint8_t *)out+done,count);
        if (n<=0) break;
        if ((uint32_t)n>count) return -1;
        done+=(uint32_t)n;
    }
    return (int)done;
}
static void fiber_probe(void *argument) {
    Re4App *a=(Re4App *)argument;unsigned i;
    for (i=0;i<60;++i) { ++a->fiber_count;Re4Fibers_Sleep(10); }
    Re4Zeebo_Log("FIBER_PROBE: 60 safe yields completed; BREW callback remained responsive");
}
static void save_probe(Re4App *a) {
    static const char path[]="fs:/mod/re4_zeebo/save/platform_probe.dat";
    static const char payload[]="RE4_ZEEBO_PLATFORM_PROBE_v1";
    char readback[sizeof(payload)];IFile *file;int wrote,got;
    IFILEMGR_MkDir(a->files,"fs:/mod/re4_zeebo/save");
    file=IFILEMGR_OpenFile(a->files,path,_OFM_CREATE);
    if (!file) { Re4Zeebo_Log("SAVE_PROBE: create failed");return; }
    wrote=IFILE_Write(file,payload,sizeof(payload));IFILE_Release(file);
    file=IFILEMGR_OpenFile(a->files,path,_OFM_READ);
    if (!file) { Re4Zeebo_Log("SAVE_PROBE: reopen failed");return; }
    got=IFILE_Read(file,readback,sizeof(readback));IFILE_Release(file);
    Re4Zeebo_Log(wrote==(int)sizeof(payload) && got==(int)sizeof(payload) &&
                 !MEMCMP(payload,readback,sizeof(payload))?"SAVE_PROBE: close/reopen/readback OK":"SAVE_PROBE: verification failed");
}
static void tick(void *context) {
    Re4App *a=(Re4App *)context;
    Re4InputState input;
    if (!a || !a->running || a->suspended) return;
    if (!a->stage) {
        Re4PackIO io;FileInfo info;
        status(a,"Inicializando servicos BREW e pacote...");
        save_probe(a);
        a->package=IFILEMGR_OpenFile(a->files,RE4_ZEEBO_DATA,_OFM_READ);
        if (!a->package) status(a,"game.zpk ausente; aguardando preparo dos dados.");
        else if (IFILE_GetInfo(a->package,&info)!=SUCCESS) status(a,"Nao foi possivel obter tamanho do pacote.");
        else {
            io.context=a->package;io.size=(uint32_t)info.dwSize;io.read_at=read_at;
            if (Re4Pack_Open(&a->pack,&io)) status(a,a->pack.error);
            else status(a,"Indice do pacote validado. Testando primeiro bloco...");
        }
        if (Re4Fibers_Create(fiber_probe,a,8192)<0) status(a,"Falha ao criar tarefa ARM de validacao.");
        ++a->stage;
    }
    else if (a->stage==1) {
        unsigned i;
        for (i=0;i<a->pack.files;++i) {
            uint32_t size=Re4Pack_Size(&a->pack,i);
            if (size) {
                uint8_t sample[64];int n=Re4Pack_Read(&a->pack,i,0,sample,sizeof(sample));
                if (n<0) status(a,a->pack.error);
                else {
                    status(a,"Leitura/descompressao/CRC do bloco: OK.");
                    if(Re4Validation_Start(&a->pack)) status(a,"Falha ao iniciar validacao KOS.");
                }
                break;
            }
        }
        ++a->stage;
    }
    Re4Input_HidPoll();
    if(Re4Engine_State()!=RE4_ENGINE_FAILED){
        unsigned step;
        Re4PVR_Tick(GETUPTIMEMS());Re4Audio_Pump();
        for(step=0;step<4 && Re4Engine_State()!=RE4_ENGINE_FAILED;++step)Re4Fibers_Pump(1);
    }
    if(a->stage==2 && Re4Validation_State()==2) {
        int engine_result;
        Re4Validation_Stop();
        Re4FS_Bind(&a->pack);
        engine_result=Re4Engine_Start();
        if(engine_result>0) status(a,"Motor RE4 iniciado; aguardando primeiro quadro.");
        else if(engine_result==0) status(a,"Pacote + tarefas KOS OK; entrada do motor ainda nao ligada.");
        else status(a,"Falha ao criar tarefa do motor; consulte o log.");
        ++a->stage;
    }
    else if(a->stage==2 && Re4Validation_State()<0) { status(a,"Falha na validacao KOS; consulte o log.");++a->stage; }
    if(a->stage==3 && Re4Engine_State()==RE4_ENGINE_FAILED) {
        if(a->gfx_ready){Re4GLES_Shutdown(&a->gfx);a->gfx_ready=FALSE;}
        status(a,"Falha no motor; consulte re4_zeebo.log.");a->stage=4;
    }
    Re4Input_HidPoll();Re4Input_GetState(&input);
    if (input.buttons!=a->last_buttons) { ++a->input_changes;a->last_buttons=input.buttons; }
    if (!a->last_ui || GETUPTIMEMS()-a->last_ui>=250) { draw(a);a->last_ui=GETUPTIMEMS(); }
    if (++a->ticks%150==0) {
        char report[192],keys[100];
        Re4Input_GetDiagnostics(keys,sizeof(keys));
        snprintf(report,sizeof(report),"VALIDATION fiber_steps=%lu input_changes=%lu %s",
                 (unsigned long)a->fiber_count,(unsigned long)a->input_changes,keys);
        Re4Zeebo_Log(report);
    }
    ISHELL_SetTimer(a->shell,1,tick,a);
}
static boolean event(Re4App *a,AEEEvent e,uint16 key,uint32 data) {
    (void)data;
    switch(e) {
        case EVT_APP_START:
            a->running=TRUE;a->suspended=FALSE;
            if (!a->files && ISHELL_CreateInstance(a->shell,AEECLSID_FILEMGR,(void **)&a->files)!=SUCCESS) {
                STRLCPY(a->status,"IFileMgr indisponivel",sizeof(a->status));draw(a);return TRUE;
            }
            a->gfx_ready=Re4GLES_Init(&a->gfx,a->shell,a->display);
            if(!Re4Audio_Attach(a->shell))Re4Zeebo_Log("AUDIO: MediaPCM initialization failed");
            if (a->gfx_ready) Re4Zeebo_Log("GLES: EGL window/context initialized through AEECLSID_GL/EGL");
            else { char gl_error[80];snprintf(gl_error,sizeof(gl_error),"GLES: initialization failed at stage %d",a->gfx.stage);Re4Zeebo_Log(gl_error); }
            Re4Input_Init();Re4Input_HidInit(a->shell);
            #if RE4DC_ENGINE_LINKED
            status(a,"RE4_ZEEBO v0.13: ENGINE_LINK=LINKED, GLES10_320x240, FAR4M_FOG1.5M");
            #else
            status(a,"RE4_ZEEBO_BOOTSTRAP v0.3: KOS + package integration, ENGINE_LINK=NOT_LINKED");
            #endif
            ISHELL_SetTimer(a->shell,1,tick,a);return TRUE;
        case EVT_APP_SUSPEND:
            a->suspended=TRUE;ISHELL_CancelTimer(a->shell,tick,a);Re4Input_Init();
            Re4Audio_Suspend();
            if(a->gfx_ready) { Re4GLES_Shutdown(&a->gfx);a->gfx_ready=FALSE; }
            return TRUE;
        case EVT_APP_RESUME:
            a->running=TRUE;a->suspended=FALSE;a->home_down=a->home_armed=a->home_press=FALSE;
            a->gfx_ready=Re4GLES_Init(&a->gfx,a->shell,a->display);
            if(!Re4Audio_Attach(a->shell))Re4Zeebo_Log("AUDIO: MediaPCM resume failed");
            if(a->gfx_ready) Re4Zeebo_Log("GLES: context restored after resume");
            else { char gl_error[80];snprintf(gl_error,sizeof(gl_error),"GLES: resume failed at stage %d",a->gfx.stage);Re4Zeebo_Log(gl_error); }
            Re4Input_HidInit(a->shell);ISHELL_SetTimer(a->shell,1,tick,a);return TRUE;
        case EVT_APP_STOP:
            a->running=FALSE;ISHELL_CancelTimer(a->shell,tick,a);return TRUE;
        case EVT_KEY_PRESS:
        case EVT_KEY:
            if (key==AVK_CLR) {
                uint32 now=GETUPTIMEMS();
                if (e==EVT_KEY && (a->home_down || a->home_press)) { a->home_press=FALSE;return TRUE; }
                if (e==EVT_KEY_PRESS && a->home_down) return TRUE;
                a->home_down=a->home_press=(e==EVT_KEY_PRESS);
                if (a->home_armed && now-a->last_home<=400) {
                    a->running=FALSE;ISHELL_CancelTimer(a->shell,tick,a);
                    ISHELL_CloseApplet(a->shell,FALSE);return TRUE;
                }
                a->home_armed=TRUE;a->last_home=now;Re4Input_TapKey(AVK_SEND);return TRUE;
            }
            if (e==EVT_KEY) Re4Input_TapKey(key);else Re4Input_SetKey(key,TRUE);
            return TRUE;
        case EVT_KEY_RELEASE:
            if (key==AVK_CLR) a->home_down=FALSE;else Re4Input_SetKey(key,FALSE);
            return TRUE;
        default:return FALSE;
    }
}
static void release(void *context) {
    Re4App *a=(Re4App *)context;
    ISHELL_CancelTimer(a->shell,tick,a);Re4Validation_Stop();Re4Fibers_Reset();Re4Input_HidClose();
    Re4Audio_Close();
    if(a->gfx_ready) { Re4GLES_Shutdown(&a->gfx);a->gfx_ready=FALSE; }
    Re4PVR_Shutdown();
    Re4Pack_Close(&a->pack);
    if (a->package) IFILE_Release(a->package);
    if (a->files) IFILEMGR_Release(a->files);
    Re4Memory_Reset();
    if (sApp==a) sApp=NULL;
}
int AEEClsCreateInstance(AEECLSID cls,IShell *shell,IModule *module,void **out) {
    Re4App *a;*out=NULL;
    if (cls!=AEECLSID_RE4_ZEEBO) return AEE_EFAILED;
    if (!AEEApplet_New(sizeof(Re4App),cls,shell,module,(IApplet **)out,(AEEHANDLER)event,(PFNFREEAPPDATA)release)) return AEE_EFAILED;
    a=(Re4App *)*out;a->shell=a->applet.m_pIShell;a->display=a->applet.m_pIDisplay;sApp=a;
    return AEE_SUCCESS;
}
