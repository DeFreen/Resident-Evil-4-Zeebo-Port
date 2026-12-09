#include "re4_engine.h"
#include "re4_kos.h"
#include "re4_memory.h"
#include "re4_renderer.h"
#include <stdint.h>
#include <stdio.h>

/* The 3DS build renames src/game/main.cpp to this entry. Keep it weak until
   the recovered game objects are part of the Zeebo link. */
#if RE4DC_ENGINE_LINKED
extern int re4dc_game_main(void);
#else
extern int re4dc_game_main(void) __attribute__((weak));
#endif

enum { ENGINE_STACK_BYTES = 128u * 1024u };
static int engine_state;
static kthread_t *engine_thread;
extern char __module_start__[],end[];
extern void (*__preinit_array_start[])(void),(*__preinit_array_end[])(void);
extern void (*__init_array_start[])(void),(*__init_array_end[])(void);
extern int pvr_init_defaults(void);
extern int snd_init(void);
static int constructors_run;
void Re4Engine_Fail(const char *message) {
    engine_state=RE4_ENGINE_FAILED;Re4Zeebo_Log(message);
    thd_exit((void *)(intptr_t)-1);
    for(;;)thd_sleep(1000);
}

static void *engine_entry(void *unused) {
    int result;
    char line[112];
    (void)unused;
    if(!constructors_run) {
        void (**ctor)(void);
        constructors_run=1;
        for(ctor=__preinit_array_start;ctor<__preinit_array_end;++ctor)if(*ctor)(*ctor)();
        for(ctor=__init_array_start;ctor<__init_array_end;++ctor)if(*ctor)(*ctor)();
    }
    /* Reserve virtual GPU/sound memory before the game sizes its arena. */
    if(pvr_init_defaults()!=0)Re4Engine_Fail("ENGINE: PVR preparation failed");
    if(snd_init()!=0)Re4Engine_Fail("ENGINE: AICA preparation failed");
    if(Re4Renderer_Prepare())Re4Engine_Fail("ENGINE: insufficient RAM for GLES vertex buffer");
    Re4Zeebo_Log("ENGINE: entering re4dc_game_main on cooperative KOS task");
    result = re4dc_game_main();
    snprintf(line, sizeof(line), "ENGINE: game entry returned %d", result);
    Re4Zeebo_Log(line);
    engine_state = RE4_ENGINE_RETURNED;
    return (void *)(intptr_t)result;
}

int Re4Engine_Start(void) {
    kthread_attr_t attr;
    if (engine_state == RE4_ENGINE_RUNNING) return 1;
    if (!re4dc_game_main) {
        engine_state = RE4_ENGINE_ABSENT;
        Re4Zeebo_Log("ENGINE: re4dc_game_main is not linked; game was not started");
        return 0;
    }
    if(Re4Memory_SetImage((uintptr_t)__module_start__,(uintptr_t)end)) {
        engine_state=RE4_ENGINE_FAILED;
        Re4Zeebo_Log("ENGINE: loaded image does not fit RAM budget");return -1;
    }
    Re4Kos_Init();
    attr.create_detached = false;
    attr.stack_size = ENGINE_STACK_BYTES;
    attr.stack_ptr = NULL;
    attr.prio = PRIO_DEFAULT;
    attr.label = "RE4 game main";
    attr.disable_tls = false;
    engine_state = RE4_ENGINE_FAILED;
    engine_thread = thd_create_ex(&attr, engine_entry, NULL);
    if (!engine_thread) {
        Re4Zeebo_Log("ENGINE: failed to allocate game task/stack");
        return -1;
    }
    engine_state = RE4_ENGINE_RUNNING;
    Re4Zeebo_Log("ENGINE: game task queued; cooperative scheduler owns frame yields");
    return 1;
}

int Re4Engine_State(void) { return engine_state; }
