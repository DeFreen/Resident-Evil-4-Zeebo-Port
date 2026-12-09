#include "re4_kos.h"
#include "re4_fibers.h"
#include <string.h>
#include <errno.h>
#include <limits.h>
#define KEY_COUNT 16
typedef struct KosSlot {
    kthread_t thread;
    int used,fiber,detached,irq_depth,wake_error,saved_errno;
    void *(*routine)(void *);
    void *argument;
    void *specific[KEY_COUNT];
} KosSlot;
static KosSlot slots[RE4_FIBER_MAX],kernel;
static unsigned next_tid=1,key_mask;
static void (*destructors[KEY_COUNT])(void *);
static uint32_t last_clock;
static uint64_t high_clock;
static int initialized;
static unsigned interrupt_depth;
static struct { irq_hdl_t callback;void *argument; } irq_handlers[128];
static KosSlot *slot_for(kthread_t *thread) {
    unsigned i;
    if (thread==&kernel.thread) return &kernel;
    for (i=0;i<RE4_FIBER_MAX;++i) if (slots[i].used && thread==&slots[i].thread) return &slots[i];
    return NULL;
}
static KosSlot *self(void) {
    int handle=Re4Fibers_Current();unsigned i;
    for (i=0;i<RE4_FIBER_MAX;++i) if (slots[i].used && slots[i].fiber==handle) return &slots[i];
    return &kernel;
}
void Re4Kos_Init(void) {
    if (initialized) return;
    memset(&kernel,0,sizeof(kernel));kernel.thread.state=STATE_RUNNING;kernel.thread.prio=PRIO_DEFAULT;
    strcpy(kernel.thread.label,"BREW-host");last_clock=Re4Zeebo_Milliseconds();high_clock=0;initialized=1;
}
int Re4Kos_CanYield(void) { KosSlot *s=self();return initialized && s!=&kernel && !interrupt_depth && !s->irq_depth; }
kthread_t *thd_get_current(void) { Re4Kos_Init();return &self()->thread; }
static void yield(KosSlot *s) {
    s->saved_errno=errno;Re4Fibers_Sleep(0);errno=s->saved_errno;s->thread.state=STATE_RUNNING;
}
static void clean_keys(KosSlot *s) {
    unsigned pass,i;
    for (pass=0;pass<4;++pass) for (i=0;i<KEY_COUNT;++i) if (s->specific[i] && destructors[i]) {
        void *value=s->specific[i];s->specific[i]=NULL;destructors[i](value);
    }
}
static void entry(void *argument) {
    KosSlot *s=(KosSlot *)argument;s->thread.state=STATE_RUNNING;
    thd_exit(s->routine(s->argument));
}
static void reap_detached(void) {
    unsigned i;
    for (i=0;i<RE4_FIBER_MAX;++i) if (slots[i].used && slots[i].detached &&
        Re4Fibers_Finished(slots[i].fiber)==1 && slots[i].fiber!=Re4Fibers_Current()) {
        Re4Fibers_Destroy(slots[i].fiber);memset(&slots[i],0,sizeof(slots[i]));
    }
}
kthread_t *thd_create_ex(const kthread_attr_t *attr,void *(*routine)(void *),void *argument) {
    unsigned i;uint32_t bytes;void *borrowed;
    Re4Kos_Init();reap_detached();
    if (!routine) { errno=EINVAL;return NULL; }
    bytes=attr && attr->stack_size?(uint32_t)attr->stack_size:16384;
    borrowed=attr?attr->stack_ptr:NULL;
    /* Like the validated 3DS layer, tiny SDK task stacks get a native stack.
       Larger caller-owned stacks are reused instead of duplicated. */
    if (bytes<16384) { bytes=16384;borrowed=NULL; }
    for (i=0;i<RE4_FIBER_MAX;++i) if (!slots[i].used) {
        KosSlot *s=&slots[i];memset(s,0,sizeof(*s));
        s->routine=routine;s->argument=argument;s->detached=attr && attr->create_detached;
        s->fiber=Re4Fibers_CreateEx(entry,s,bytes,borrowed,0);
        if (s->fiber<0) return NULL;
        s->used=1;s->thread.tid=(tid_t)next_tid++;
        s->thread.prio=s->thread.real_prio=attr && attr->prio?attr->prio:PRIO_DEFAULT;
        s->thread.flags=s->detached?THD_DETACHED:0;
        s->thread.state=STATE_READY;s->thread.stack=borrowed;s->thread.stack_size=bytes;
        s->thread.cpu_time.scheduled=timer_ms_gettime64();
        thd_set_label(&s->thread,attr && attr->label?attr->label:"re4-task");
        Re4Fibers_SetPriority(s->fiber,s->thread.prio);return &s->thread;
    }
    errno=EAGAIN;return NULL;
}
kthread_t *thd_create(bool detached,void *(*routine)(void *),void *arg) {
    kthread_attr_t attr;memset(&attr,0,sizeof(attr));attr.create_detached=detached;return thd_create_ex(&attr,routine,arg);
}
void thd_exit(void *value) {
    if(re4dc_inside_int()){errno=EPERM;return;}
    KosSlot *s=self();if (s==&kernel) { errno=EPERM;return; }
    clean_keys(s);s->thread.rv=value;s->thread.state=STATE_FINISHED;
    Re4Fibers_Wake(&s->thread,0,0);Re4Fibers_Exit();
}
int thd_join(kthread_t *thread,void **value) {
    KosSlot *s=slot_for(thread);
    if (!s || s==&kernel || s->detached || s==self()) { errno=EINVAL;return -1; }
    while (thread->state!=STATE_FINISHED) if (genwait_wait(thread,"join",0)) return -1;
    if (value) *value=thread->rv;
    return thd_destroy(thread);
}
int thd_detach(kthread_t *thread) {
    KosSlot *s=slot_for(thread);if (!s || s==&kernel || s->detached) { errno=EINVAL;return -1; }
    s->detached=1;thread->flags|=THD_DETACHED;reap_detached();return 0;
}
int thd_destroy(kthread_t *thread) {
    KosSlot *s=slot_for(thread);
    if (!s || s==&kernel || s==self()) { errno=EINVAL;return -1; }
    Re4Fibers_Wake(thread,0,ECANCELED);
    if (Re4Fibers_Destroy(s->fiber)) return -1;
    memset(s,0,sizeof(*s));return 0;
}
void thd_pass(void) { KosSlot *s=self();if(re4dc_inside_int()){errno=EPERM;return;}if (s==&kernel) return;s->thread.state=STATE_READY;yield(s); }
void thd_sleep(unsigned ms) {
    KosSlot *s=self();if(re4dc_inside_int()){errno=EPERM;return;}if (s==&kernel) { errno=EWOULDBLOCK;return; }
    s->thread.state=STATE_WAIT;s->saved_errno=errno;Re4Fibers_Sleep(ms?ms:1);errno=s->saved_errno;s->thread.state=STATE_RUNNING;
}
int thd_set_prio(kthread_t *thread,prio_t priority) {
    KosSlot *s=slot_for(thread);if (!s || priority<0) { errno=EINVAL;return -1; }
    thread->prio=thread->real_prio=priority;return s==&kernel?0:Re4Fibers_SetPriority(s->fiber,priority);
}
prio_t thd_get_prio(const kthread_t *thread) { return thread?thread->prio:PRIO_DEFAULT; }
tid_t thd_get_id(const kthread_t *thread) { return thread?thread->tid:0; }
kthread_t *thd_by_tid(tid_t tid) {
    unsigned i;if (!tid) return &kernel.thread;
    for (i=0;i<RE4_FIBER_MAX;++i) if (slots[i].used && slots[i].thread.tid==tid) return &slots[i].thread;
    return NULL;
}
int thd_each(int (*cb)(kthread_t *,void *),void *arg) {
    unsigned i;if (!cb) { errno=EINVAL;return -1; }
    if (cb(&kernel.thread,arg)) return 0;
    for (i=0;i<RE4_FIBER_MAX;++i) if (slots[i].used && cb(&slots[i].thread,arg)) break;
    return 0;
}
const char *thd_get_label(const kthread_t *thread) { return thread?thread->label:""; }
void thd_set_label(kthread_t *thread,const char *label) {
    if (thread) { strncpy(thread->label,label?label:"",sizeof(thread->label)-1);thread->label[sizeof(thread->label)-1]=0; }
}
void thd_add_to_runnable(kthread_t *thread,bool front) {
    KosSlot *s=slot_for(thread);(void)front;
    if (s && s!=&kernel && thread->state!=STATE_FINISHED) { thread->state=STATE_READY;Re4Fibers_Ready(s->fiber); }
}
int thd_remove_from_runnable(kthread_t *thread) {
    KosSlot *s=slot_for(thread);
    if (!s || s==&kernel) { errno=EINVAL;return -1; }
    if (Re4Fibers_Park(s->fiber)) return -1;
    thread->state=STATE_WAIT;return 0;
}
int thd_block_now(irq_context_t *context) {
    KosSlot *s=self();(void)context;
    if (s==&kernel) { errno=EWOULDBLOCK;return -1; }
    if (s->thread.state!=STATE_WAIT) { thd_pass();return 0; }
    return genwait_wait(&s->thread,"park",0);
}
void thd_schedule(bool front) { (void)front;thd_pass(); }
int genwait_wait(void *object,const char *message,unsigned timeout) {
    KosSlot *s=self();int result;
    if (re4dc_inside_int()) { errno=EPERM;return -1; }
    if (!object || s==&kernel) { errno=EWOULDBLOCK;return -1; }
    s->thread.state=STATE_WAIT;s->thread.wait_obj=object;s->thread.wait_msg=message;s->wake_error=0;
    s->saved_errno=errno;result=Re4Fibers_Wait(object,timeout);
    if (result) s->wake_error=errno;
    errno=s->saved_errno;
    s->thread.wait_obj=NULL;s->thread.wait_msg=NULL;s->thread.state=STATE_RUNNING;
    if (result || s->wake_error) { errno=s->wake_error?s->wake_error:ETIMEDOUT;return -1; }
    return 0;
}
int genwait_wake_cnt(const void *object,int maximum,int error) {
    return Re4Fibers_Wake(object,maximum>0?(unsigned)maximum:0,error);
}
void genwait_wake_all(const void *object) { (void)genwait_wake_cnt(object,0,0); }
void genwait_wake_one(const void *object) { (void)genwait_wake_cnt(object,1,0); }
int genwait_wake_thd(const void *object,kthread_t *thread,int error) {
    KosSlot *s=slot_for(thread);
    if (!s || thread->wait_obj!=object || thread->state!=STATE_WAIT) { errno=EINVAL;return -1; }
    s->wake_error=error;thd_add_to_runnable(thread,false);return 0;
}
int mutex_init(mutex_t *m,unsigned type) {
    if (!m || type>MUTEX_TYPE_RECURSIVE) { errno=EINVAL;return -1; }
    m->type=type;m->holder=NULL;m->count=0;return 0;
}
int mutex_destroy(mutex_t *m) {
    if (!m || m->count) { errno=EBUSY;return -1; }
    m->type=MUTEX_TYPE_DESTROYED;genwait_wake_cnt(m,0,EINVAL);return 0;
}
int mutex_is_locked(const mutex_t *m) { return m && m->count!=0; }
int mutex_trylock(mutex_t *m) {
    kthread_t *thread=thd_get_current();
    if (!m || m->type==MUTEX_TYPE_DESTROYED) { errno=EINVAL;return -1; }
    if (!m->count) { m->holder=thread;m->count=1;return 0; }
    if (m->holder==thread && m->type==MUTEX_TYPE_RECURSIVE && m->count<INT_MAX) { ++m->count;return 0; }
    errno=EAGAIN;return -1;
}
int mutex_lock_timed(mutex_t *m,unsigned timeout) {
    uint64_t end=timeout?timer_ms_gettime64()+timeout:UINT64_MAX;
    if (!mutex_trylock(m)) return 0;
    if (!m || m->type==MUTEX_TYPE_DESTROYED) return -1;
    if (m->holder==thd_current && m->type!=MUTEX_TYPE_RECURSIVE) { errno=EDEADLK;return -1; }
    for (;;) {
        uint64_t now=timer_ms_gettime64();unsigned left;
        if (now>=end) { errno=ETIMEDOUT;return -1; }
        left=timeout?(unsigned)(end-now):0;
        if (genwait_wait(m,"mutex",left)) return -1;
        if (!mutex_trylock(m)) return 0;
        if (m->type==MUTEX_TYPE_DESTROYED) return -1;
    }
}
int mutex_lock_irqsafe(mutex_t *m) { if (!mutex_trylock(m)) return 0;if (re4dc_inside_int()) { errno=EPERM;return -1; }return mutex_lock_timed(m,0); }
int mutex_unlock_as_thread(mutex_t *m,kthread_t *thread) {
    if (!m || !m->count || m->holder!=thread) { errno=EPERM;return -1; }
    if (--m->count==0) { m->holder=NULL;genwait_wake_one(m); }return 0;
}
int mutex_unlock(mutex_t *m) { return mutex_unlock_as_thread(m,thd_current); }
int sem_init(semaphore_t *s,int count) { if (!s || count<0) { errno=EINVAL;return -1; }s->initialized=1;s->count=count;return 0; }
int sem_destroy(semaphore_t *s) { if (!s || !s->initialized) { errno=EINVAL;return -1; }s->initialized=0;genwait_wake_cnt(s,0,EINVAL);return 0; }
int sem_count(const semaphore_t *s) { return s && s->initialized?s->count:-1; }
int sem_trywait(semaphore_t *s) {
    if (!s || !s->initialized) { errno=EINVAL;return -1; }
    if (!s->count) { errno=EAGAIN;return -1; }--s->count;return 0;
}
int sem_wait_timed(semaphore_t *s,unsigned timeout) {
    uint64_t end=timeout?timer_ms_gettime64()+timeout:UINT64_MAX;
    while (sem_trywait(s)) {
        uint64_t now=timer_ms_gettime64();unsigned left;
        if (!s || !s->initialized) return -1;
        if (now>=end) { errno=ETIMEDOUT;return -1; }
        left=timeout?(unsigned)(end-now):0;
        if (genwait_wait(s,"semaphore",left)) return -1;
    }
    return 0;
}
int sem_wait_irqsafe(semaphore_t *s) { if (!sem_trywait(s)) return 0;if (re4dc_inside_int()) { errno=EPERM;return -1; }return sem_wait_timed(s,0); }
int sem_signal(semaphore_t *s) { if (!s || !s->initialized || s->count==INT_MAX) { errno=EINVAL;return -1; }++s->count;genwait_wake_one(s);return 0; }
irq_mask_t re4dc_irq_disable(void) { KosSlot *s=self();irq_mask_t old=(irq_mask_t)s->irq_depth;++s->irq_depth;return old; }
void re4dc_irq_restore(irq_mask_t mask) { self()->irq_depth=(int)mask; }
void re4dc_irq_enable(void) { self()->irq_depth=0; }
int re4dc_inside_int(void) { return interrupt_depth!=0; }
int Re4Kos_DispatchIRQ(irq_t code,irq_hdl_t callback,void *argument) {
    if(!callback){errno=EINVAL;return -1;}
    if(self()->irq_depth){errno=EAGAIN;return -1;}
    ++interrupt_depth;callback(code,&self()->thread.context,argument);--interrupt_depth;return 0;
}
int irq_set_handler(irq_t code,irq_hdl_t callback,void *argument) {
    if((code&31u) || code>=4096){errno=EINVAL;return -1;}
    irq_handlers[code>>5].callback=callback;irq_handlers[code>>5].argument=argument;return 0;
}
int Re4Kos_RaiseIRQ(irq_t code) {
    if((code&31u) || code>=4096){errno=EINVAL;return -1;}
    return Re4Kos_DispatchIRQ(code,irq_handlers[code>>5].callback,irq_handlers[code>>5].argument);
}
irq_context_t *arch_irq_get_context(void) { return &self()->thread.context; }
uint64_t timer_ms_gettime64(void) {
    uint32_t now=Re4Zeebo_Milliseconds();if (now<last_clock) high_clock+=UINT64_C(1)<<32;last_clock=now;return high_clock+now;
}
uint64_t timer_us_gettime64(void) { return timer_ms_gettime64()*1000u; }
uint64_t timer_ns_gettime64(void) { return timer_ms_gettime64()*1000000u; }
void timer_ms_gettime(uint32_t *s,uint32_t *ms) { uint64_t n=timer_ms_gettime64();if(s)*s=(uint32_t)(n/1000);if(ms)*ms=(uint32_t)(n%1000); }
void timer_us_gettime(uint32_t *s,uint32_t *us) { uint64_t n=timer_us_gettime64();if(s)*s=(uint32_t)(n/1000000);if(us)*us=(uint32_t)(n%1000000); }
void timer_spin_sleep(unsigned ms) { thd_sleep(ms); }
void timer_spin_sleep_bios(unsigned ms) { thd_sleep(ms); }
timer_val_t __dreamcast_get_ticks(void) { timer_val_t v;uint64_t ms=timer_ms_gettime64();v.secs=(uint32_t)(ms/1000);v.ticks=(uint32_t)(ms%1000)*12500u;return v; }
int kthread_key_create(kthread_key_t *key,void (*dtor)(void *)) {
    unsigned i;if (!key) { errno=EINVAL;return -1; }
    for(i=0;i<KEY_COUNT;++i)if(!(key_mask&(1u<<i))){key_mask|=1u<<i;destructors[i]=dtor;*key=(int)i;return 0;}
    errno=EAGAIN;return -1;
}
int kthread_key_delete(kthread_key_t key) {
    unsigned i;if(key<0 || key>=KEY_COUNT || !(key_mask&(1u<<key))){errno=EINVAL;return -1;}
    key_mask&=~(1u<<key);destructors[key]=NULL;kernel.specific[key]=NULL;
    for(i=0;i<RE4_FIBER_MAX;++i)slots[i].specific[key]=NULL;
    return 0;
}
int kthread_setspecific(kthread_key_t key,const void *value) { if(key<0 || key>=KEY_COUNT || !(key_mask&(1u<<key))){errno=EINVAL;return -1;}self()->specific[key]=(void *)value;return 0; }
void *kthread_getspecific(kthread_key_t key) { return key>=0 && key<KEY_COUNT && (key_mask&(1u<<key))?self()->specific[key]:NULL; }
void Re4Kos_Shutdown(void) {
    unsigned i;for(i=0;i<RE4_FIBER_MAX;++i)if(slots[i].used && &slots[i]!=self())thd_destroy(&slots[i].thread);
    memset(destructors,0,sizeof(destructors));key_mask=0;initialized=0;next_tid=1;high_clock=0;interrupt_depth=0;
    memset(irq_handlers,0,sizeof(irq_handlers));
}
