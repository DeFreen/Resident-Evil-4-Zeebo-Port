// Execute the actual generated VI unit with the real cooperative scheduler.
// Only the video-device declarations/registration are supplied by this fixture.
#include "re4_kos.h"
#include "re4_memory.h"
extern "C" {
#include "re4_fibers.h"
}
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstdint>
#define CHECK(c) do {if(!(c)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c);std::exit(1);}}while(0)
static uint32_t now;
static unsigned allocations,steps,posts;
static void (*callback)(uint32_t,void*);
static void *callback_data;
int re4dc_diag=0;
extern "C" {
volatile unsigned long re4dc_stage;
uint32_t Re4Zeebo_Milliseconds(void){return now;}
void Re4Zeebo_Log(const char *s){std::puts(s);}
void *Re4Zeebo_RawAlloc(size_t n){void *p=std::malloc(n);if(p)++allocations;return p;}
void Re4Zeebo_RawFree(void *p){if(p){--allocations;std::free(p);}}
void *Re4Zeebo_Alloc(size_t n){return Re4Memory_Alloc(n,16);}
void Re4Zeebo_Free(void *p){Re4Memory_Free(p);}
void re4dc_log(const char *f,...){va_list a;va_start(a,f);std::vprintf(f,a);va_end(a);}
void re4dc_threads_freshen(void){}
void re4dc_threads_dump(void){}
void vid_set_mode(int,int){}
uint32_t vid_border_color(uint8_t,uint8_t,uint8_t){return 0;}
int vblank_handler_add(void (*fn)(uint32_t,void*),void *p){callback=fn;callback_data=p;return 1;}
void VIInit(void);
void VIWaitForRetrace(void);
void (*VISetPostRetraceCallback(void (*cb)(void)))(void);
unsigned long re4dc_vi_retrace_count(void);
}
static void post(void){++posts;}
static void dispatch(irq_t,irq_context_t*,void*){callback(0,callback_data);}
static void *waiter(void*){
    const unsigned long before=re4dc_vi_retrace_count();
    VIWaitForRetrace();CHECK(re4dc_vi_retrace_count()==before+1);++steps;
    VIWaitForRetrace();CHECK(re4dc_vi_retrace_count()==before+2);++steps;
    return nullptr;
}
int main(){
    Re4Kos_Init();VIInit();CHECK(callback);VISetPostRetraceCallback(post);
    kthread_t *task=thd_create(false,waiter,nullptr);CHECK(task);
    CHECK(Re4Fibers_Pump(4)==1 && steps==0); // wait returned control to host
    CHECK(!Re4Fibers_Pump(4));
    now=17;CHECK(!Re4Kos_DispatchIRQ(0,dispatch,nullptr));
    CHECK(Re4Fibers_Pump(4)==1 && steps==1 && posts==1);
    CHECK(!Re4Fibers_Pump(4)); // second wait needs another actual retrace
    now=34;CHECK(!Re4Kos_DispatchIRQ(0,dispatch,nullptr));
    CHECK(Re4Fibers_Pump(4)==1 && steps==2 && posts==2);
    CHECK(!thd_join(task,nullptr));Re4Kos_Shutdown();Re4Fibers_Reset();CHECK(!allocations);
    std::puts("PASS real VI retrace: host regains control; two IRQs resume two waits; post callback and cleanup OK");
}
