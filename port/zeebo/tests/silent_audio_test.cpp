#include "re4_platform.h"
#include "re4_memory.h"
#include "re4_kos.h"
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstdarg>
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
static uint32_t now;
extern "C" {
uint32_t Re4Zeebo_Milliseconds(void){return now;}
void Re4Zeebo_Log(const char *s){std::puts(s);}
void *Re4Zeebo_RawAlloc(size_t n){return std::malloc(n);}
void Re4Zeebo_RawFree(void *p){std::free(p);}
void *Re4Zeebo_Alloc(size_t n){return Re4Memory_Alloc(n,16);}
void Re4Zeebo_Free(void *p){Re4Memory_Free(p);}
void re4dc_log(const char*,...){}
// These test traps ensure the silent backend neither opens PCM nor decodes RAM.
int Re4AudioStream_Init(IShell*){std::abort();}
void Re4AudioStream_Push(const void*,uint32_t){std::abort();}
uint32_t Re4AudioStream_Buffered(void){std::abort();}
void Re4AudioStream_Suspend(void){}
void Re4AudioStream_Close(void){}
uint8_t *k3ds_aica_ram(void){std::abort();}
void k3ds_audio_init(void);
void k3ds_aica_kos_start(int,uint32_t,uint32_t,uint32_t,bool,uint32_t,uint32_t,uint32_t);
void k3ds_aica_kos_stop(int);
int k3ds_aica_kos_pos(int,uint32_t*);
int k3ds_aica_voice_on(int);
}
int main(){
    Re4Kos_Init();CHECK(Re4Audio_Attach(nullptr));k3ds_audio_init();
    now=1000;Re4Audio_Pump();
    k3ds_aica_kos_start(0,0,0,1000,false,10000,255,128);
    now=1040;Re4Audio_Pump();uint32_t pos=0;CHECK(k3ds_aica_kos_pos(0,&pos));
    CHECK(pos>=398 && pos<=400 && k3ds_aica_voice_on(0));
    now=1200;Re4Audio_Pump();CHECK(!k3ds_aica_voice_on(0));CHECK(k3ds_aica_kos_pos(0,&pos) && pos==999);
    k3ds_aica_kos_start(1,0,3,1000,true,10000,255,128);
    now=1250;Re4Audio_Pump();CHECK(k3ds_aica_kos_pos(1,&pos) && pos<1000 && k3ds_aica_voice_on(1));
    now=1400;Re4Audio_Pump();CHECK(k3ds_aica_kos_pos(1,&pos) && pos<1000 && k3ds_aica_voice_on(1));
    uint32_t before=pos;Re4Audio_Suspend();now=5000;Re4Audio_Pump();
    CHECK(k3ds_aica_kos_pos(1,&pos) && pos==before); // suspend adds no fake elapsed samples
    k3ds_aica_kos_stop(1);CHECK(!k3ds_aica_voice_on(1));Re4Audio_Close();Re4Kos_Shutdown();
    std::puts("PASS silent audio: no PCM/decoding, real-time position, one-shot end, loop, stop and suspend");
}
