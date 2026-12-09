/* Exercise the same scheduling C code with Windows fibers. ARM assembly is
   checked separately with the VM's compiler and on the physical console. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "re4_context.h"
extern void Re4Fiber_Enter(void *argument);
static VOID WINAPI enter(LPVOID argument) { Re4Fiber_Enter(argument); }
int Re4HostContext_Create(Re4Context *context,void *argument,size_t bytes) {
    if(!IsThreadAFiber() && !ConvertThreadToFiber(NULL)) return -1;
    context->fiber=CreateFiberEx(bytes,bytes,FIBER_FLAG_FLOAT_SWITCH,enter,argument);
    return context->fiber?0:-1;
}
void Re4HostContext_Destroy(Re4Context *context) { if(context->fiber)DeleteFiber(context->fiber);context->fiber=NULL; }
void Re4Context_Swap(Re4Context *from,Re4Context *to) { from->fiber=GetCurrentFiber();SwitchToFiber(to->fiber); }
