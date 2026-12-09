#ifndef RE4_ZEEBO_MEMORY_H
#define RE4_ZEEBO_MEMORY_H
#include "re4_runtime.h"
#ifdef __cplusplus
extern "C" {
#endif
#define RE4_EXTERNAL_RESERVE (4u*1024u*1024u)
typedef struct Re4MemoryInfo { size_t live,peak,limit; unsigned allocations; } Re4MemoryInfo;
int Re4Memory_SetImage(uintptr_t begin,uintptr_t end);
void *Re4Memory_Alloc(size_t size,size_t alignment);
void *Re4Memory_Realloc(void *pointer,size_t size);
void Re4Memory_Free(void *pointer);
int Re4Memory_IsRAM(uintptr_t address);
void Re4Memory_Info(Re4MemoryInfo *info);
void Re4Memory_Reset(void);
void *Re4Zeebo_RawAlloc(size_t size);
void Re4Zeebo_RawFree(void *pointer);
#ifdef __cplusplus
}
#endif
#endif
