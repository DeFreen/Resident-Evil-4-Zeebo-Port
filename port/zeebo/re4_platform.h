#ifndef RE4_ZEEBO_PLATFORM_H
#define RE4_ZEEBO_PLATFORM_H
#include "re4_runtime.h"
#include "re4_engine.h"
typedef struct _IShell IShell;
#ifdef __cplusplus
extern "C" {
#endif
int Re4Audio_Attach(IShell *shell);
void Re4Audio_Pump(void);
void Re4Audio_Suspend(void);
void Re4Audio_Close(void);
void k3ds_input_poll(void);
uint64_t k3ds_us(void);
void re4dc_log(const char *format,...);
#ifdef __cplusplus
}
#endif
#endif
