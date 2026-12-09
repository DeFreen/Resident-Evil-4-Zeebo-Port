#ifndef RE4_ZEEBO_FIBERS_H
#define RE4_ZEEBO_FIBERS_H
#include "re4_runtime.h"
#define RE4_FIBER_MAX 32
#define RE4_FIBER_STACK_MAX (128u*1024u)
#define RE4_FIBER_STACK_BUDGET (1024u*1024u)
typedef void (*Re4FiberEntry)(void *);
int Re4Fibers_Create(Re4FiberEntry entry, void *argument, uint32_t stack_bytes);
int Re4Fibers_CreateEx(Re4FiberEntry entry,void *argument,uint32_t bytes,void *borrowed_stack,int auto_reap);
int Re4Fibers_Current(void);
int Re4Fibers_Destroy(int handle);
int Re4Fibers_Finished(int handle);
int Re4Fibers_SetPriority(int handle,int priority);
int Re4Fibers_Ready(int handle);
int Re4Fibers_Park(int handle);
int Re4Fibers_Wait(const void *object,uint32_t timeout_ms);
int Re4Fibers_Wake(const void *object,unsigned maximum,int result);
void Re4Fibers_Exit(void);
/* Runs ready fibers until they yield, then returns control to the BREW timer.
   Cooperative only: this does not pretend to provide KOS preemption. */
unsigned Re4Fibers_Pump(unsigned switches);
void Re4Fibers_Sleep(uint32_t milliseconds);
void Re4Fibers_Reset(void);
#endif
