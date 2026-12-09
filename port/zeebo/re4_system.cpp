
#include "re4_platform.h"
#include "re4_kos.h"
#include <kos/dbgio.h>
#include <dc/g2bus.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
extern "C" {
void assert_msg(int condition,const char *message){if(!condition)Re4Engine_Fail(message?message:"ENGINE: assertion failed");}
uint64_t k3ds_us(void){return timer_us_gettime64();}
void arch_exit(void){Re4Engine_Fail("ENGINE: arch_exit requested; inspect earlier log lines");}
void arch_reboot(void){arch_exit();}
// ARM code is linked resident; the game never executes modified SH4 code.
void arch_icache_sync_range(uintptr_t,size_t){}
void arch_icache_inval_range(uintptr_t,size_t){}
int hardware_sys_mode(int *region){if(region)*region=1;return 0;}
uintptr_t __align_up(uintptr_t n,uintptr_t a){return a?(n+a-1)&~(a-1):n;}
int __is_aligned(uintptr_t n,uintptr_t a){return a&&!(n&(a-1));}
float __fabsf(float x){return fabsf(x);}
double __frsqrte(double x){return 1.0/sqrt(x);}
unsigned long RE4DC_HW32(unsigned long address){
    if((address&0xffffe000u)==0xa05f8000u){extern volatile uint32_t re4dc_pvr_regs[];return re4dc_pvr_regs[(address&0x1fff)/4];}
    // No physical GD-ROM/DMA engine is busy: reads are synchronous ZPK reads.
    if(address==0xa05f7418u)return 0;
    return g2_read_32(address);
}
unsigned re4dc_cdrom_stale_done,re4dc_cdrom_early_done;
static dbgio_handler_t *handlers[4];
int dbgio_add_handler(dbgio_handler_t *h){for(unsigned i=0;i<4;++i)if(!handlers[i]){handlers[i]=h;return 0;}return -1;}
int dbgio_dev_select(const char*){return -1;}
int dbgio_write_str(const char *s){Re4Zeebo_Log(s);return int(strlen(s));}
int dbgio_printf(const char *fmt,...){char b[256];va_list a;va_start(a,fmt);int n=vsnprintf(b,sizeof b,fmt,a);va_end(a);Re4Zeebo_Log(b);return n;}
int dbglog_level=7;
void dbglog_set_level(int n){dbglog_level=n;}
// The 3DS hook only controls its credit overlay. Keep title transitions in
// the Zeebo log; the scene itself comes entirely from the game TA stream.
void k3ds_title_tick(int rno){static int previous=-1;if(rno!=previous){char b[64];snprintf(b,sizeof b,"TITLE: source state %d",rno);Re4Zeebo_Log(b);previous=rno;}}
}
