#include "re4_kos.h"
#include "re4_memory.h"
#include "re4_fs.h"
#include "re4_fibers.h"
#include "re4_validation.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL %s:%d: %s (errno %d)\n",__FILE__,__LINE__,#x,errno);exit(1);} }while(0)
static uint32_t now;
static unsigned raw_count;
uint32_t Re4Zeebo_Milliseconds(void) { return now; }
void Re4Zeebo_Log(const char *s) { puts(s); }
void *Re4Zeebo_RawAlloc(size_t n) { void *p=malloc(n);if(p)++raw_count;return p; }
void Re4Zeebo_RawFree(void *p) { if(p){--raw_count;free(p);} }
void *Re4Zeebo_Alloc(size_t n) { return Re4Memory_Alloc(n,16); }
void Re4Zeebo_Free(void *p) { Re4Memory_Free(p); }
static int sequence[32],sequence_count,object,wait_errors[2];
static semaphore_t sem;
static mutex_t mutex;
static kthread_key_t key;
static unsigned dtor_count;
static void interrupt(irq_t code,irq_context_t *context,void *p) {
    CHECK(code==7 && context && irq_inside_int());CHECK(!Re4Kos_CanYield());++*(int *)p;
    CHECK(genwait_wait(&object,"forbidden IRQ wait",1)==-1 && errno==EPERM);
}
static void destructor(void *p) { CHECK(p==(void *)123);++dtor_count; }
static void *producer(void *p) {
    (void)p;CHECK(Re4Kos_CanYield());{irq_mask_t mask=irq_disable();CHECK(!Re4Kos_CanYield());irq_restore(mask);CHECK(Re4Kos_CanYield());}sequence[sequence_count++]=1;CHECK(!mutex_lock(&mutex));
    CHECK(!kthread_setspecific(key,(void *)123));thd_sleep(5);
    CHECK(kthread_getspecific(key)==(void *)123);CHECK(!mutex_unlock(&mutex));
    CHECK(!sem_signal(&sem));return (void *)42;
}
static void *consumer(void *p) {
    (void)p;sequence[sequence_count++]=2;CHECK(!sem_wait(&sem));
    CHECK(!mutex_lock(&mutex));CHECK(!mutex_unlock(&mutex));sequence[sequence_count++]=3;
    CHECK(!kthread_getspecific(key));return NULL;
}
static void *waiter(void *p) {
    unsigned id=(unsigned)(uintptr_t)p;
    CHECK(genwait_wait(&object,"test",10)==-1);wait_errors[id]=errno;return NULL;
}
static void *parked(void *p) { ++*(int *)p;return NULL; }
static void runtime(void) {
    kthread_t *a,*b;void *rv;int hits=0;Re4MemoryInfo info;void *m,*n;
    CHECK(!Re4Memory_SetImage(0x1000,0x2000));CHECK(Re4Memory_IsRAM(0x1000));CHECK(!Re4Memory_IsRAM(0x2000));
    m=Re4Memory_Alloc(100,4096);CHECK(m && !((uintptr_t)m&4095));memset(m,7,100);
    CHECK(Re4Memory_IsRAM((uintptr_t)m+99));CHECK(!Re4Memory_IsRAM((uintptr_t)m+100));
    n=Re4Memory_Realloc(m,200);CHECK(n && ((unsigned char *)n)[99]==7);Re4Memory_Free(n);
    Re4Memory_Info(&info);CHECK(!info.live && !info.allocations);
    CHECK(!Re4Memory_SetImage(0,0));CHECK(!Re4Memory_Alloc(32u*1024*1024,16));
    Re4Kos_Init();CHECK(!Re4Kos_CanYield());{
        irq_mask_t mask=irq_disable();CHECK(Re4Kos_DispatchIRQ(7,interrupt,&hits)==-1 && errno==EAGAIN);
        irq_restore(mask);CHECK(!Re4Kos_DispatchIRQ(7,interrupt,&hits));CHECK(hits==1 && !irq_inside_int());hits=0;
    }
    CHECK(!sem_init(&sem,0));CHECK(!mutex_init(&mutex,MUTEX_TYPE_NORMAL));CHECK(!kthread_key_create(&key,destructor));
    a=thd_create(false,producer,NULL);b=thd_create(false,consumer,NULL);CHECK(a && b);
    CHECK(Re4Fibers_Pump(20)==2 && sequence_count==2);now=4;CHECK(!Re4Fibers_Pump(20));
    now=5;CHECK(Re4Fibers_Pump(20)==2);CHECK(sequence_count==3 && sequence[0]==1 && sequence[1]==2 && sequence[2]==3);
    CHECK(dtor_count==1);CHECK(!thd_join(a,&rv) && rv==(void *)42);CHECK(!thd_join(b,NULL));
    a=thd_create(false,waiter,(void *)0);b=thd_create(false,waiter,(void *)1);CHECK(a && b);
    CHECK(Re4Fibers_Pump(10)==2);CHECK(genwait_wake_cnt(&object,1,ECANCELED)==1);
    CHECK(Re4Fibers_Pump(10)==1);CHECK(wait_errors[0]==ECANCELED && !wait_errors[1]);
    now=15;CHECK(Re4Fibers_Pump(10)==1);CHECK(wait_errors[1]==ETIMEDOUT);CHECK(!thd_join(a,NULL));CHECK(!thd_join(b,NULL));
    a=thd_create(false,parked,&hits);CHECK(a);CHECK(!thd_remove_from_runnable(a));CHECK(!Re4Fibers_Pump(10) && !hits);
    thd_add_to_runnable(a,false);CHECK(Re4Fibers_Pump(10)==1 && hits==1);CHECK(!thd_join(a,NULL));
    CHECK(!sem_destroy(&sem));CHECK(!mutex_destroy(&mutex));CHECK(!kthread_key_delete(key));
    Re4Kos_Shutdown();Re4Fibers_Reset();CHECK(!raw_count);puts("PASS memory, scheduling, sleep/timeout, wake-one errors, TLS, semaphore, mutex, parked task, join/cleanup");
}
static int disk_read(void *context,uint32_t offset,void *out,uint32_t bytes) {
    FILE *f=(FILE *)context;if(fseek(f,(long)offset,SEEK_SET))return -1;return (int)fread(out,1,bytes,f);
}
static void package(const char *path) {
    FILE *f=fopen(path,"rb");Re4Pack pack;Re4PackIO io;unsigned i,checked=0,dirs=0;file_t root;const dirent_t *entry;
    unsigned char *a=malloc(131073),*b=malloc(131073);CHECK(f && a && b);CHECK(!fseek(f,0,SEEK_END));
    io.context=f;io.size=(uint32_t)ftell(f);io.read_at=disk_read;CHECK(!Re4Pack_Open(&pack,&io));Re4FS_Bind(&pack);
    root=fs_open("/cd",O_RDONLY|O_DIR);CHECK(root>=0);
    while((entry=fs_readdir(root))) { ++dirs;CHECK(*entry->name); }CHECK(!errno && dirs);CHECK(!fs_close(root));
    for(i=0;i<pack.files;++i) {
        char full[200];uint32_t size=Re4Pack_Size(&pack,i),positions[3];unsigned j;file_t x,y;struct stat st;
        snprintf(full,sizeof(full),"/cd/%s",Re4Pack_Name(&pack,i));x=fs_open(full,O_RDONLY);y=fs_open(full,O_RDONLY);
        CHECK(x>=0 && y>=0 && fs_total(x)==(ssize_t)size);CHECK(!fs_stat(full,&st,0) && st.st_size==(off_t)size);
        positions[0]=0;positions[1]=size>65530?65530:0;positions[2]=size>17?size-17:0;
        for(j=0;j<3;++j) {
            int got=Re4Pack_Read(&pack,i,positions[j],a,131073);CHECK(got>=0);
            CHECK(fs_seek(x,positions[j],SEEK_SET)==(off_t)positions[j]);CHECK(fs_read(x,b,131073)==got);CHECK(!memcmp(a,b,(size_t)got));++checked;
        }
        CHECK(fs_tell(y)==0);CHECK(!fs_close(x));CHECK(fs_read(x,a,1)==-1 && errno==EBADF);CHECK(!fs_close(y));
    }
    CHECK(fs_open("/cd/../bad",O_RDONLY)==-1 && errno==EINVAL);
    CHECK(fs_open("/cd/anything",O_WRONLY)==-1 && errno==EROFS);
    CHECK(fs_open("/cd/missing-file-123",O_RDONLY)==-1 && errno==ENOENT);
    CHECK(!Re4Validation_Start(&pack));
    for(i=0;i<100 && Re4Validation_State()==1;++i) { ++now;Re4Fibers_Pump(4); }
    CHECK(Re4Validation_State()==2);Re4Validation_Stop();Re4Fibers_Reset();
    i=pack.files;Re4FS_Bind(NULL);Re4Pack_Close(&pack);fclose(f);free(a);free(b);CHECK(!raw_count);
    printf("PASS ZPK/KOS filesystem: %u files, %u random/cross-block/EOF reads, %u root entries, independent descriptors, stale handle rejection\n",i,checked,dirs);
}
int main(int argc,char **argv) { runtime();if(argc>1)package(argv[1]);return 0; }
