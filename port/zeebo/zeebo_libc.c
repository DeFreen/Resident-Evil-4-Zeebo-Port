#include <sys/stat.h>
#include <sys/types.h>
#include <sys/time.h>
#include <stddef.h>
#include <errno.h>
#include <utime.h>
#include <AEEStdLib.h>
#include "re4_memory.h"
#include "re4_fs.h"
#include "re4_engine.h"
struct _reent;

/* All engine/dependency allocations must use the BREW application heap. */
void *__wrap_malloc(size_t size) { return Re4Memory_Alloc(size,16); }
void __wrap_free(void *ptr) { Re4Memory_Free(ptr); }
void *__wrap_calloc(size_t count, size_t size)
{
    size_t bytes;
    void *ptr;
    if (size && count > (size_t)-1 / size) { errno = ENOMEM; return NULL; }
    bytes = count * size;
    ptr = __wrap_malloc(bytes);
    if (ptr) MEMSET(ptr, 0, bytes);
    return ptr;
}
void *__wrap_realloc(void *ptr, size_t size)
{
    return Re4Memory_Realloc(ptr,size);
}
void *__wrap_memalign(size_t alignment,size_t size) { return Re4Memory_Alloc(size,alignment); }
void *aligned_alloc(size_t alignment,size_t size) {
    if(!alignment || size%alignment){errno=EINVAL;return NULL;}
    return Re4Memory_Alloc(size,alignment);
}
void *__wrap__memalign_r(struct _reent *r,size_t a,size_t n) { (void)r;return Re4Memory_Alloc(n,a); }
void *__wrap__malloc_r(struct _reent *r, size_t n) { (void)r; return __wrap_malloc(n); }
void *__wrap__calloc_r(struct _reent *r, size_t n, size_t s) { (void)r; return __wrap_calloc(n, s); }
void *__wrap__realloc_r(struct _reent *r, void *p, size_t n) { (void)r; return __wrap_realloc(p, n); }
void __wrap__free_r(struct _reent *r, void *p) { (void)r; __wrap_free(p); }

/* Newlib support required by the ARM GCC runtime used by the BREW SDK. */
int _close(int fd) { return fs_close(fd); }
int _open(const char *path, int flags, int mode)
{
    (void)mode;return fs_open(path,flags);
}
int _stat(const char *path, struct stat *st)
{
    return fs_stat(path,st,0);
}
int _unlink(const char *path) { (void)path; errno = ENOSYS; return -1; }
int utime(const char *path, const struct utimbuf *times)
{
    (void)path; (void)times; errno = ENOSYS; return -1;
}
void _exit(int status) { (void)status; Re4Engine_Fail("ENGINE: libc exit requested; inspect the log"); }
int _fstat(int fd, struct stat *st) {
    if(fd>=0 && fd<=2 && st) { MEMSET(st,0,sizeof(*st));st->st_mode=S_IFCHR;return 0; }
    return Re4FS_FStat(fd,st);
}
int _getpid(void) { return 1; }
int _gettimeofday(struct timeval *tv, void *tz)
{
    (void)tz;
    if (tv) {
        uint32_t ms=Re4Zeebo_Milliseconds();
        /* Uptime fallback for libc intervals, not the game's calendar API. */
        tv->tv_sec  = ms/1000;
        tv->tv_usec = (ms%1000)*1000;
    }
    return 0;
}
int _isatty(int fd) { if(fd>=0 && fd<=2)return 1;errno=ENOTTY;return 0; }
int _kill(int pid, int sig) { (void)pid; (void)sig; errno = EINVAL; return -1; }
off_t _lseek(int fd, off_t pos, int whence) { return fs_seek(fd,pos,whence); }
int _read(int fd, void *buf, unsigned int count) { if(!fd)return 0;return (int)fs_read(fd,buf,count); }
void *_sbrk(ptrdiff_t incr) { (void)incr; errno = ENOMEM; return (void *)-1; }
int _write(int fd, const void *buf, unsigned int count) {
    unsigned int done=0;
    if(fd!=1 && fd!=2)return (int)fs_write(fd,buf,count);
    if(!buf && count){errno=EINVAL;return -1;}
    while(done<count) {
        char text[192];unsigned n=count-done;
        if(n>=sizeof(text))n=sizeof(text)-1;
        MEMCPY(text,(const char *)buf+done,n);text[n]=0;Re4Zeebo_Log(text);done+=n;
    }
    return (int)count;
}
void *__gnu_Unwind_Find_exidx(void *pc, int *count)
{
    (void)pc;
    if (count) *count = 0;
    return 0;
}

/* No CRT startup object is linked for a BREW module. */
void *__dso_handle = 0;
