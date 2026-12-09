#ifndef RE4DC_ZEEBO_PRE_H
#define RE4DC_ZEEBO_PRE_H
#define RE4DC_ZEEBO 1
#include "re4_memory.h"
#ifndef __declspec
#define __declspec(x) __attribute__((x))
#endif
#ifndef __nonnull_all
#define __nonnull_all __attribute__((nonnull))
#endif
#ifndef __nonnull
#define __nonnull(...) __attribute__((nonnull(__VA_ARGS__)))
#endif
#ifndef __printflike
#define __printflike(a,b) __attribute__((format(printf,a,b)))
#endif
#ifndef __depr
#define __depr(message) __attribute__((deprecated(message)))
#endif
#ifdef __cplusplus
#include <new>
#define PLACEMENT_NEW_DEFINED 1
extern "C" float sqrtf(float);
extern "C" void *aligned_alloc(size_t alignment,size_t size);
template<class To,class From> static inline To re4_bit_cast(const From &v) {
    static_assert(sizeof(To)==sizeof(From),"bit cast size");To result;__builtin_memcpy(&result,&v,sizeof(result));return result;
}
#define __builtin_bit_cast(T,v) re4_bit_cast<T>(v)
template<class T> static inline const T &re4_clamp(const T &value,const T &low,const T &high) {
    return value<low?low:high<value?high:value;
}
template<class T> static inline T *re4_addressof(T &v) {
    return reinterpret_cast<T *>(&const_cast<char &>(reinterpret_cast<const volatile char &>(v)));
}
#define __builtin_addressof(v) re4_addressof(v)
static inline float re4dc_fsrra(float x) { return 1.0f/sqrtf(x); }
/* C++11 overloads replace the 3DS compiler's C++17 if-constexpr helpers.
   Integer offsets retain their exact bits. Only tracked native RAM receives
   the console pointer sign used by the recovered relocation tests. */
template<class T> static inline signed long RE4_S32(T v) { return (signed long)v; }
template<class T> static inline unsigned long RE4_U32(T v) { return (unsigned long)v; }
template<class T> static inline signed long RE4_S32(T *v) {
    uintptr_t a=(uintptr_t)v;return (signed long)(Re4Memory_IsRAM(a)?a|0x80000000ul:a);
}
template<class T> static inline unsigned long RE4_U32(T *v) { return (unsigned long)RE4_S32(v); }
template<class T> static inline signed long RE4_REL(T v) {
    uintptr_t a=(uintptr_t)v;return (signed long)(Re4Memory_IsRAM(a)?a|0x80000000ul:a);
}
#endif
#define RE4_OTTAG(p) ((unsigned long)(p)|0x80000000ul)
#define RE4_OTPTR(v) ((unsigned long)(v)&0x7ffffffful)
#define RE4_RAM_LO 1u
#define RE4_RAM_END 0x80000000u
/* Hardware-register access must be supplied by the Zeebo PVR adapter. */
#ifdef __cplusplus
extern "C" unsigned long RE4DC_HW32(unsigned long address);
#endif
#endif
