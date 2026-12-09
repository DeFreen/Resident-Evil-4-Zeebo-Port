#include "re4_memory.h"
#include <string.h>
#include <errno.h>
#define ALLOCATION_LIMIT 4096u
typedef struct Allocation { uintptr_t start,end; void *raw; size_t charge; } Allocation;
static Allocation table[ALLOCATION_LIMIT];
static unsigned count;
static uintptr_t image_lo,image_hi;
static size_t live,peak,limit=RE4_ZEEBO_RAM_LIMIT-RE4_EXTERNAL_RESERVE;
static unsigned lower_bound(uintptr_t value) {
    unsigned low=0,high=count;
    while (low<high) { unsigned mid=low+(high-low)/2;if (table[mid].start<value) low=mid+1;else high=mid; }
    return low;
}
int Re4Memory_SetImage(uintptr_t begin,uintptr_t end) {
    size_t bytes;
    if (end<begin || end-begin>RE4_ZEEBO_RAM_LIMIT-RE4_EXTERNAL_RESERVE) { errno=ENOMEM;return -1; }
    bytes=(size_t)(end-begin);
    if (live>RE4_ZEEBO_RAM_LIMIT-RE4_EXTERNAL_RESERVE-bytes) { errno=ENOMEM;return -1; }
    image_lo=begin;image_hi=end;limit=RE4_ZEEBO_RAM_LIMIT-RE4_EXTERNAL_RESERVE-bytes;
    return 0;
}
void *Re4Memory_Alloc(size_t size,size_t alignment) {
    void *raw;uintptr_t start;size_t charge;unsigned at;
    if (!size) size=1;
    if (alignment<16) alignment=16;
    if ((alignment&(alignment-1)) || alignment>65536 || size>(size_t)-1-(alignment-1)) { errno=EINVAL;return NULL; }
    charge=size+alignment-1;
    if (count==ALLOCATION_LIMIT || live>limit || charge>limit-live) { errno=ENOMEM;return NULL; }
    raw=Re4Zeebo_RawAlloc(charge);
    if (!raw) { errno=ENOMEM;return NULL; }
    start=((uintptr_t)raw+alignment-1)&~(uintptr_t)(alignment-1);
    if (start>UINTPTR_MAX-size) { Re4Zeebo_RawFree(raw);errno=ENOMEM;return NULL; }
    at=lower_bound(start);
    memmove(table+at+1,table+at,(count-at)*sizeof(*table));
    table[at].start=start;table[at].end=start+size;table[at].raw=raw;table[at].charge=charge;
    ++count;live+=charge;if (live>peak) peak=live;
    return (void *)start;
}
void Re4Memory_Free(void *pointer) {
    unsigned at;
    if (!pointer) return;
    at=lower_bound((uintptr_t)pointer);
    if (at==count || table[at].start!=(uintptr_t)pointer) { errno=EINVAL;Re4Zeebo_Log("MEMORY: rejected foreign/interior free");return; }
    Re4Zeebo_RawFree(table[at].raw);live-=table[at].charge;--count;
    memmove(table+at,table+at+1,(count-at)*sizeof(*table));
}
void *Re4Memory_Realloc(void *pointer,size_t bytes) {
    unsigned at;size_t old;void *next;
    if (!pointer) return Re4Memory_Alloc(bytes,16);
    if (!bytes) { Re4Memory_Free(pointer);return NULL; }
    at=lower_bound((uintptr_t)pointer);
    if (at==count || table[at].start!=(uintptr_t)pointer) { errno=EINVAL;return NULL; }
    old=(size_t)(table[at].end-table[at].start);
    if (bytes<=old) return pointer;
    /* Reserve the real overlap, rather than concealing old+new peak usage. */
    next=Re4Memory_Alloc(bytes,16);if (!next) return NULL;
    memcpy(next,pointer,old);Re4Memory_Free(pointer);return next;
}
int Re4Memory_IsRAM(uintptr_t address) {
    unsigned at;
    if (image_lo<=address && address<image_hi) return 1;
    at=lower_bound(address);
    if (at<count && table[at].start==address) return 1;
    return at>0 && address<table[at-1].end;
}
void Re4Memory_Info(Re4MemoryInfo *info) {
    if (!info) return;
    info->live=live;info->peak=peak;info->limit=limit;info->allocations=count;
}
void Re4Memory_Reset(void) {
    while(count) { --count;Re4Zeebo_RawFree(table[count].raw); }
    memset(table,0,sizeof table);live=peak=0;image_lo=image_hi=0;
    limit=RE4_ZEEBO_RAM_LIMIT-RE4_EXTERNAL_RESERVE;
}
