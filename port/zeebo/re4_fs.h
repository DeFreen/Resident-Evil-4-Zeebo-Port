#ifndef RE4_ZEEBO_FS_H
#define RE4_ZEEBO_FS_H
#include "re4_package.h"
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#include <fcntl.h>
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
#ifdef __cplusplus
extern "C" {
#endif
typedef int file_t;
#define FILEHND_INVALID (-1)
#ifndef O_DIR
#define O_DIR 0x1000
#endif
typedef struct kos_dirent { int size;char name[256];time_t time;uint32_t attr; } dirent_t;
void Re4FS_Bind(Re4Pack *pack);
file_t fs_open(const char *path,int mode);
int fs_close(file_t file);
ssize_t fs_read(file_t file,void *output,size_t bytes);
ssize_t fs_write(file_t file,const void *input,size_t bytes);
off_t fs_seek(file_t file,off_t offset,int whence);
off_t fs_tell(file_t file);
ssize_t fs_total(file_t file);
int64_t fs_total64(file_t file);
const dirent_t *fs_readdir(file_t file);
int fs_rewinddir(file_t file);
int fs_stat(const char *path,struct stat *info,int flags);
int Re4FS_FStat(file_t file,struct stat *info);
void *fs_mmap(file_t file);
int fs_ioctl(file_t file,int command,const void *argument);
#ifdef __cplusplus
}
#endif
#endif
