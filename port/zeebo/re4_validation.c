#include "re4_validation.h"
#include "re4_kos.h"
#include "re4_fs.h"
#include "re4_memory.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
static semaphore_t gate;
static mutex_t lock;
static kthread_t *worker,*supervisor;
static int state,progress;
static Re4Pack *package;
static int fail(const char *why) { state=-1;Re4Zeebo_Log(why);return -1; }
static void *work(void *unused) {
    unsigned i;(void)unused;
    if(mutex_lock(&lock)) { fail("KOS_PROBE: mutex lock failed");return NULL; }
    for(i=0;i<10;++i) { ++progress;thd_sleep(1); }
    if(mutex_unlock(&lock) || sem_signal(&gate)) fail("KOS_PROBE: mutex/semaphore release failed");
    return (void *)(uintptr_t)0x524534;
}
static void *check(void *unused) {
    void *result=NULL;unsigned i;char report[192];Re4MemoryInfo info;(void)unused;
    if(sem_wait_timed(&gate,5000) || thd_join(worker,&result)) { worker=NULL;fail("KOS_PROBE: wait/join failed");return NULL; }
    worker=NULL;
    if(progress!=10 || result!=(void *)(uintptr_t)0x524534) { fail("KOS_PROBE: task result mismatch");return NULL; }
    if(mutex_lock(&lock) || mutex_unlock(&lock)) { fail("KOS_PROBE: mutex ownership failed");return NULL; }
    Re4Zeebo_Log("KOS_PROBE: sleep + semaphore + mutex + join OK; BREW remained responsive");
    for(i=0;i<package->files;++i) if(Re4Pack_Size(package,i)>=64) {
        uint8_t a[64],b[64];file_t fd;char path[200];
        snprintf(path,sizeof(path),"/cd/%s",Re4Pack_Name(package,i));fd=fs_open(path,O_RDONLY);
        if(fd<0) { fail("KOS_FS_PROBE: open failed");return NULL; }
        if(Re4Pack_Read(package,i,0,a,sizeof(a))!=64 || fs_read(fd,b,sizeof(b))!=64 || memcmp(a,b,sizeof(a))) {
            fs_close(fd);fail("KOS_FS_PROBE: readback failed");return NULL;
        }
        fs_close(fd);Re4Zeebo_Log("KOS_FS_PROBE: /cd file open/read/close through game.zpk OK");break;
    }
    if(i==package->files) { fail("KOS_FS_PROBE: no nonempty file");return NULL; }
    Re4Memory_Info(&info);
    snprintf(report,sizeof(report),"MEMORY: tracked_live=%lu peak=%lu limit=%lu allocations=%u; PHASE=PLATFORM_PROBE",
             (unsigned long)info.live,(unsigned long)info.peak,(unsigned long)info.limit,info.allocations);
    Re4Zeebo_Log(report);state=2;return NULL;
}
int Re4Validation_Start(Re4Pack *pack) {
    if(state || !pack || !pack->index) return -1;
    package=pack;Re4FS_Bind(pack);Re4Kos_Init();sem_init(&gate,0);mutex_init(&lock,MUTEX_TYPE_NORMAL);
    progress=0;state=1;worker=thd_create(false,work,NULL);supervisor=thd_create(false,check,NULL);
    if(!worker || !supervisor) { Re4Validation_Stop();return fail("KOS_PROBE: task allocation failed"); }
    return 0;
}
int Re4Validation_State(void) { return state; }
void Re4Validation_Stop(void) {
    Re4Kos_Shutdown();Re4FS_Bind(NULL);worker=supervisor=NULL;package=NULL;state=0;
}
