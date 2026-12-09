#ifndef RE4_ZEEBO_KOS_H
#define RE4_ZEEBO_KOS_H
#include "re4_runtime.h"
#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef int tid_t;
typedef int prio_t;
typedef uint32_t irq_mask_t;
typedef struct irq_context {
    uint32_t pc,pr,gbr,vbr,mach,macl,sr,fpul,fr[16],frbank[16],r[16],fpscr;
} irq_context_t;
typedef unsigned irq_t;
typedef void (*irq_hdl_t)(irq_t,irq_context_t *,void *);
#define EXC_UNHANDLED_EXC 0x07e0u
#define EXC_DOUBLE_FAULT 0x0780u
int irq_set_handler(irq_t code,irq_hdl_t callback,void *argument);
int Re4Kos_RaiseIRQ(irq_t code);
typedef enum kthread_state { STATE_ZOMBIE=0,STATE_RUNNING=1,STATE_READY=2,STATE_WAIT=3,STATE_POLLING=4,STATE_FINISHED=5 } kthread_state_t;
typedef struct kthread {
    irq_context_t context;
    tid_t tid;
    prio_t prio,real_prio;
    unsigned flags;
    kthread_state_t state;
    void *wait_obj;
    const char *wait_msg;
    int (*poll_cb)(void *);
    uint64_t wait_timeout;
    struct { uint64_t scheduled,total; } cpu_time;
    char label[64],pwd[64];
    void *stack;
    size_t stack_size;
    void *rv;
    /* Per-task software XMTRX for the ARM replacement of SH4ZAM. */
    float matrix[3][4];
} kthread_t;
typedef struct kthread_attr {
    bool create_detached;
    size_t stack_size;
    void *stack_ptr;
    prio_t prio;
    const char *label;
    bool disable_tls;
} kthread_attr_t;
#define PRIO_DEFAULT 10
#define PRIO_MAX 4096
#define THD_DETACHED 4
#define THD_DISABLE_TLS 16
#define KTHREAD_LABEL_SIZE 64
typedef struct kos_mutex { unsigned type;kthread_t *holder;int count; } mutex_t;
#define MUTEX_TYPE_NORMAL 0
#define MUTEX_TYPE_OLDNORMAL 1
#define MUTEX_TYPE_ERRORCHECK 2
#define MUTEX_TYPE_RECURSIVE 3
#define MUTEX_TYPE_DESTROYED 4
#define MUTEX_INITIALIZER { MUTEX_TYPE_NORMAL,NULL,0 }
#define MUTEX_INITIALIZER_RECURSIVE { MUTEX_TYPE_RECURSIVE,NULL,0 }
typedef struct semaphore { int initialized,count; } semaphore_t;
#define SEM_INITIALIZER(n) {1,(n)}
typedef struct timer_value { uint32_t secs,ticks; } timer_val_t;
typedef int kthread_key_t;
void Re4Kos_Init(void);
void Re4Kos_Shutdown(void);
int Re4Kos_CanYield(void);
int Re4Kos_DispatchIRQ(irq_t code,irq_hdl_t callback,void *argument);
kthread_t *thd_get_current(void);
#define thd_current (thd_get_current())
kthread_t *thd_create_ex(const kthread_attr_t *attr,void *(*routine)(void *),void *argument);
kthread_t *thd_create(bool detached,void *(*routine)(void *),void *argument);
int thd_join(kthread_t *thread,void **value);
int thd_detach(kthread_t *thread);
int thd_destroy(kthread_t *thread);
void thd_exit(void *value);
void thd_pass(void);
void thd_sleep(unsigned milliseconds);
int thd_set_prio(kthread_t *thread,prio_t priority);
prio_t thd_get_prio(const kthread_t *thread);
tid_t thd_get_id(const kthread_t *thread);
kthread_t *thd_by_tid(tid_t id);
int thd_each(int (*callback)(kthread_t *,void *),void *argument);
const char *thd_get_label(const kthread_t *thread);
void thd_set_label(kthread_t *thread,const char *label);
void thd_add_to_runnable(kthread_t *thread,bool front);
int thd_remove_from_runnable(kthread_t *thread);
int thd_block_now(irq_context_t *context);
void thd_schedule(bool front);
int genwait_wait(void *object,const char *message,unsigned timeout);
int genwait_wake_cnt(const void *object,int maximum,int error);
void genwait_wake_all(const void *object);
void genwait_wake_one(const void *object);
int genwait_wake_thd(const void *object,kthread_t *thread,int error);
int mutex_init(mutex_t *mutex,unsigned type);
int mutex_destroy(mutex_t *mutex);
int mutex_is_locked(const mutex_t *mutex);
int mutex_trylock(mutex_t *mutex);
int mutex_lock_timed(mutex_t *mutex,unsigned timeout);
int mutex_lock_irqsafe(mutex_t *mutex);
int mutex_unlock(mutex_t *mutex);
int mutex_unlock_as_thread(mutex_t *mutex,kthread_t *thread);
static inline int mutex_lock(mutex_t *m) { return mutex_lock_timed(m,0); }
int sem_init(semaphore_t *sem,int count);
int sem_destroy(semaphore_t *sem);
int sem_count(const semaphore_t *sem);
int sem_trywait(semaphore_t *sem);
int sem_wait_timed(semaphore_t *sem,unsigned timeout);
int sem_wait_irqsafe(semaphore_t *sem);
int sem_signal(semaphore_t *sem);
static inline int sem_wait(semaphore_t *s) { return sem_wait_timed(s,0); }
irq_mask_t re4dc_irq_disable(void);
void re4dc_irq_restore(irq_mask_t mask);
void re4dc_irq_enable(void);
int re4dc_inside_int(void);
irq_context_t *arch_irq_get_context(void);
static inline irq_context_t *irq_get_context(void) { return arch_irq_get_context(); }
static inline irq_mask_t irq_disable(void) { return re4dc_irq_disable(); }
static inline void irq_restore(irq_mask_t mask) { re4dc_irq_restore(mask); }
static inline void irq_enable(void) { re4dc_irq_enable(); }
static inline int irq_inside_int(void) { return re4dc_inside_int(); }
static inline void Re4IRQ_ScopeEnd(irq_mask_t *mask) { re4dc_irq_restore(*mask); }
#define RE4_IRQ_SCOPE_NAME2(n) re4_irq_scope_##n
#define RE4_IRQ_SCOPE_NAME(n) RE4_IRQ_SCOPE_NAME2(n)
#define irq_disable_scoped() irq_mask_t RE4_IRQ_SCOPE_NAME(__LINE__) __attribute__((cleanup(Re4IRQ_ScopeEnd)))=irq_disable()
static inline irq_mask_t arch_irq_disable(void) { return re4dc_irq_disable(); }
static inline void arch_irq_restore(irq_mask_t m) { re4dc_irq_restore(m); }
static inline void arch_irq_enable(void) { re4dc_irq_enable(); }
static inline int arch_irq_inside_int(void) { return re4dc_inside_int(); }
uint64_t timer_ms_gettime64(void);
uint64_t timer_us_gettime64(void);
uint64_t timer_ns_gettime64(void);
void timer_ms_gettime(uint32_t *seconds,uint32_t *milliseconds);
void timer_us_gettime(uint32_t *seconds,uint32_t *microseconds);
void timer_spin_sleep(unsigned milliseconds);
void timer_spin_sleep_bios(unsigned milliseconds);
timer_val_t __dreamcast_get_ticks(void);
static inline struct timespec arch_timer_gettime(void) {
    timer_val_t value=__dreamcast_get_ticks();struct timespec out;
    out.tv_sec=value.secs;out.tv_nsec=(long)value.ticks*80;return out;
}
int kthread_key_create(kthread_key_t *key,void (*destructor)(void *));
int kthread_key_delete(kthread_key_t key);
int kthread_setspecific(kthread_key_t key,const void *value);
void *kthread_getspecific(kthread_key_t key);
#ifdef __cplusplus
}
#endif
#endif
