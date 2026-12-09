#include "re4_fibers.h"
#include "re4_context.h"
#include <string.h>
#include <errno.h>
enum { FREE_SLOT,READY,FINISHED,PARKED };
typedef struct Re4Fiber {
    Re4Context context;
    uint8_t *stack;
    Re4FiberEntry entry;
    void *argument;
    const void *wait_object;
    uint32_t wake,sequence,stack_bytes;
    int state,handle,priority,auto_reap,owned,deadline,wait_result;
} Re4Fiber;
static Re4Fiber fibers[RE4_FIBER_MAX];
static Re4Context host;
static int current=-1;
static unsigned cursor,generation;
static uint32_t sequence,stack_live;
extern void Re4Fiber_Trampoline(void);
static Re4Fiber *lookup(int handle) {
    Re4Fiber *f;
    if (handle<0) return NULL;
    f=&fibers[(unsigned)handle&31u];
    return f->state!=FREE_SLOT && f->handle==handle?f:NULL;
}
int Re4Fibers_Current(void) { return current<0?-1:fibers[current].handle; }
void Re4Fibers_Exit(void) {
    Re4Fiber *f;
    if (current<0) return;
    f=&fibers[current];f->state=FINISHED;
    Re4Context_Swap(&f->context,&host);
    for (;;) {} /* Finished fibers cannot be scheduled again. */
}
void Re4Fiber_Enter(Re4Fiber *fiber) { fiber->entry(fiber->argument);Re4Fibers_Exit(); }
int Re4Fibers_CreateEx(Re4FiberEntry entry,void *argument,uint32_t bytes,void *borrowed,int auto_reap) {
    unsigned i;
    if (!entry || bytes<4096 || bytes>RE4_FIBER_STACK_MAX || bytes>RE4_FIBER_STACK_BUDGET-stack_live ||
        (borrowed && ((uintptr_t)borrowed&7u))) { errno=EINVAL;return -1; }
    for (i=0;i<RE4_FIBER_MAX;++i) if (!fibers[i].state) {
        Re4Fiber *f=&fibers[i];
        memset(f,0,sizeof(*f));
        f->stack=borrowed?(uint8_t *)borrowed:(uint8_t *)Re4Zeebo_Alloc(bytes+16);
        if (!f->stack) { errno=ENOMEM;return -1; }
        f->owned=!borrowed;
        if (f->owned) memset(f->stack,0xa5,16);
        f->entry=entry;f->argument=argument;f->wake=Re4Zeebo_Milliseconds();
        f->stack_bytes=bytes;f->priority=10;f->auto_reap=auto_reap;
        generation=(generation+1u)&0x03ffffffu;if (!generation) generation=1;
        f->handle=(int)(generation<<5|i);
#ifdef RE4_ZEEBO_HOST_TEST
        if (Re4HostContext_Create(&f->context,f,bytes)) {
            if (f->owned) Re4Zeebo_Free(f->stack);
            memset(f,0,sizeof(*f));return -1;
        }
#else
        f->context.r[0]=(uint32_t)(uintptr_t)f;
        f->context.sp=(uint32_t)((uintptr_t)(f->stack+bytes+(f->owned?16:0))&~(uintptr_t)7);
        f->context.lr=(uint32_t)(uintptr_t)Re4Fiber_Trampoline;
#endif
        f->state=READY;stack_live+=bytes;return f->handle;
    }
    errno=EAGAIN;return -1;
}
int Re4Fibers_Create(Re4FiberEntry entry,void *argument,uint32_t bytes) { return Re4Fibers_CreateEx(entry,argument,bytes,NULL,1); }
int Re4Fibers_Destroy(int handle) {
    Re4Fiber *f=lookup(handle);
    if (!f || handle==Re4Fibers_Current()) { errno=EINVAL;return -1; }
#ifdef RE4_ZEEBO_HOST_TEST
    Re4HostContext_Destroy(&f->context);
#endif
    if (f->owned) Re4Zeebo_Free(f->stack);
    stack_live-=f->stack_bytes;memset(f,0,sizeof(*f));return 0;
}
int Re4Fibers_Finished(int handle) { Re4Fiber *f=lookup(handle);return f?f->state==FINISHED:-1; }
int Re4Fibers_SetPriority(int handle,int priority) {
    Re4Fiber *f=lookup(handle);if (!f || priority<0) { errno=EINVAL;return -1; }
    f->priority=priority;return 0;
}
int Re4Fibers_Ready(int handle) {
    Re4Fiber *f=lookup(handle);if (!f || f->state==FINISHED) { errno=EINVAL;return -1; }
    f->state=READY;f->deadline=0;f->wait_object=NULL;f->wait_result=0;return 0;
}
int Re4Fibers_Park(int handle) {
    Re4Fiber *f=lookup(handle);
    if (!f || f->state==FINISHED) { errno=EINVAL;return -1; }
    f->state=PARKED;f->deadline=0;f->wait_object=NULL;return 0;
}
unsigned Re4Fibers_Pump(unsigned budget) {
    unsigned done=0;
    if (current>=0) return 0;
    while (done<budget) {
        unsigned n;int best=-1;
        uint32_t now=Re4Zeebo_Milliseconds();
        for (n=0;n<RE4_FIBER_MAX;++n) {
            unsigned id=(cursor+n)%RE4_FIBER_MAX;
            Re4Fiber *f=&fibers[id];
            if (f->state==PARKED && f->deadline && (int32_t)(now-f->wake)>=0) {
                f->state=READY;f->deadline=0;f->wait_result=f->wait_object?-1:0;
            }
            if (f->state==READY && (best<0 || f->priority<fibers[best].priority)) best=(int)id;
        }
        if (best<0) break;
        cursor=((unsigned)best+1u)%RE4_FIBER_MAX;
        current=best;Re4Context_Swap(&host,&fibers[best].context);current=-1;++done;
        {
            Re4Fiber *f=&fibers[best];unsigned j;
            if (f->owned) for (j=0;j<16;++j) if (f->stack[j]!=0xa5) {
                f->state=FINISHED;Re4Zeebo_Log("FIBER: stack guard corrupted");break;
            }
            if (f->state==FINISHED && f->auto_reap) Re4Fibers_Destroy(f->handle);
        }
    }
    return done;
}
int Re4Fibers_Wait(const void *object,uint32_t timeout) {
    Re4Fiber *f;
    if (current<0 || timeout>0x7fffffffu) { errno=EINVAL;return -1; }
    f=&fibers[current];f->state=PARKED;f->wait_object=object;f->deadline=timeout!=0;
    f->wake=Re4Zeebo_Milliseconds()+timeout;f->wait_result=0;f->sequence=++sequence;
    Re4Context_Swap(&f->context,&host);
    f->wait_object=NULL;
    if (f->wait_result) { errno=f->wait_result<0?ETIMEDOUT:f->wait_result;return -1; }
    return 0;
}
int Re4Fibers_Wake(const void *object,unsigned maximum,int result) {
    unsigned woke=0;
    if (!object) return 0;
    for (;;) {
        unsigned i;int best=-1;
        for (i=0;i<RE4_FIBER_MAX;++i) {
            Re4Fiber *f=&fibers[i];
            if (f->state!=PARKED || f->wait_object!=object) continue;
            if (best<0 || f->priority<fibers[best].priority ||
                (f->priority==fibers[best].priority && (int32_t)(f->sequence-fibers[best].sequence)<0)) best=(int)i;
        }
        if (best<0 || (maximum && woke==maximum)) break;
        fibers[best].state=READY;fibers[best].deadline=0;fibers[best].wait_result=result;++woke;
    }
    return (int)woke;
}
void Re4Fibers_Sleep(uint32_t ms) {
    if (current<0) return;
    if (ms) { (void)Re4Fibers_Wait(NULL,ms);return; }
    fibers[current].state=READY;Re4Context_Swap(&fibers[current].context,&host);
}
void Re4Fibers_Reset(void) {
    unsigned i;if (current>=0) return;
    for (i=0;i<RE4_FIBER_MAX;++i) if (fibers[i].state) Re4Fibers_Destroy(fibers[i].handle);
    cursor=0;
}
