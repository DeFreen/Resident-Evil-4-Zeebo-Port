#ifndef RE4_ZEEBO_CONTEXT_H
#define RE4_ZEEBO_CONTEXT_H
#include "re4_runtime.h"
#ifdef RE4_ZEEBO_HOST_TEST
typedef struct Re4Context { void *fiber; } Re4Context;
int Re4HostContext_Create(Re4Context *context,void *argument,size_t bytes);
void Re4HostContext_Destroy(Re4Context *context);
#else
typedef struct Re4Context { uint32_t r[8],sp,lr; } Re4Context;
#endif
void Re4Context_Swap(Re4Context *old_context,Re4Context *next);
#endif
