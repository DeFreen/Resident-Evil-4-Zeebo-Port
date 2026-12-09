
#include "re4_pvr.h"
#include "re4_kos.h"
#include "re4_platform.h"
#include <dc/asic.h>
#include <dc/vblank.h>
#include <dc/pvr.h>
#include "pvr_internal.h"
#include <string.h>
namespace {
struct Handler {asic_evt_handler callback;void *data;};
Handler vblank[8];
asic_evt_handler_entry_t asic[1024];
bool enabled[1024];
unsigned last_tick,phase;bool clock_started;
void dispatch(irq_t,irq_context_t*,void*) {
    k3ds_input_poll();
    ++pvr_state.vbl_count;
    for(unsigned i=0;i<8;++i){Handler h=vblank[i];if(h.callback)h.callback(ASIC_EVT_PVR_VBLANK_BEGIN,h.data);}
    const unsigned code=ASIC_EVT_PVR_VBLANK_BEGIN;
    if(enabled[code]&&asic[code].hdl)asic[code].hdl(code,asic[code].data);
}
}
extern "C" {
int vblank_handler_add(asic_evt_handler callback,void *data){
    if(!callback)return -1;for(unsigned i=0;i<8;++i)if(!vblank[i].callback){vblank[i].callback=callback;vblank[i].data=data;return int(i+1);}return -1;
}
int vblank_handler_remove(int handle){if(handle<1||handle>8)return -1;vblank[handle-1].callback=0;vblank[handle-1].data=0;return 0;}
asic_evt_handler_entry_t asic_evt_set_handler(uint16_t code,asic_evt_handler callback,void *data){
    asic_evt_handler_entry_t old={};if(code>=1024)return old;old=asic[code];asic[code].hdl=callback;asic[code].data=data;return old;
}
void asic_evt_remove_handler(uint16_t code){if(code<1024)memset(&asic[code],0,sizeof asic[code]);}
void asic_evt_enable(uint16_t code,uint8_t){if(code<1024)enabled[code]=true;}
void asic_evt_disable(uint16_t code,uint8_t){if(code<1024)enabled[code]=false;}
void asic_evt_disable_all(void){memset(enabled,0,sizeof enabled);}
void Re4PVR_Tick(unsigned now){
    if(!clock_started){last_tick=now;clock_started=true;return;}
    unsigned delta=now-last_tick;last_tick=now;
    // Suspend is wall time, not thousands of queued game interrupts on resume.
    if(delta>250)delta=0;
    phase+=delta*60;
    while(phase>=1000){if(Re4Kos_DispatchIRQ(0,dispatch,0))break;phase-=1000;}
}
}
