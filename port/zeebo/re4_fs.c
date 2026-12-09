/* The existing KOS /cd contract, backed by independently seekable ZPK files.
   The shared 64 KiB decode cache is safe because package reads never yield. */
#include "re4_fs.h"
#include "re4_memory.h"
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <limits.h>
#define FD_COUNT 32
typedef struct Handle {
    int used,token,index,directory;
    uint32_t position,cursor;
    uint8_t *mapped;
    uint32_t mapped_size;
    char prefix[192];
    dirent_t entry;
} Handle;
static Handle handles[FD_COUNT];
static Re4Pack *mounted;
static unsigned generation;
void Re4FS_Bind(Re4Pack *pack) {
    unsigned i;
    for(i=0;i<FD_COUNT;++i) if(handles[i].used && handles[i].mapped) Re4Memory_Free(handles[i].mapped);
    memset(handles,0,sizeof(handles));mounted=pack && pack->index?pack:NULL;
}
static Handle *get(file_t fd) {
    Handle *h;
    if(fd<32) { errno=EBADF;return NULL; }
    h=&handles[(unsigned)fd&31u];
    if(!h->used || h->token!=fd) { errno=EBADF;return NULL; }return h;
}
static int canonical(const char *path,char *out) {
    unsigned length=0,part=0;
    if (!path) { errno=EINVAL;return -1; }
    if (!strncmp(path,"/cd",3) && (!path[3] || path[3]=='/')) path+=3;
    else if (path[0]=='/') { errno=ENOENT;return -1; }
    while(*path=='/') ++path;
    while(*path) {
        unsigned char c=(unsigned char)*path++;
        if(c=='\\') c='/';
        if(c=='/') {
            if(!part || (part==1 && out[length-1]=='.') || (part==2 && out[length-1]=='.' && out[length-2]=='.')) { errno=EINVAL;return -1; }
            part=0;
        } else ++part;
        if(c>='A' && c<='Z') c+='a'-'A';
        if(c=='-') c='_';
        if(c<32 || c>=127 || c==':' || length>=190) { errno=ENAMETOOLONG;return -1; }
        out[length++]=(char)c;
    }
    if(part==1 && length && out[length-1]=='.') { errno=EINVAL;return -1; }
    if(part==2 && out[length-1]=='.' && out[length-2]=='.') { errno=EINVAL;return -1; }
    if(length && out[length-1]=='/') --length;
    out[length]=0;return 0;
}
static int has_directory(const char *name) {
    unsigned i;size_t n=strlen(name);
    if(!n) return 1;
    for(i=0;i<mounted->files;++i) {
        const char *p=Re4Pack_Name(mounted,i);
        if(!strncmp(p,name,n) && p[n]=='/') return 1;
    }return 0;
}
file_t fs_open(const char *path,int mode) {
    unsigned i;char name[192];int index=-1,directory=(mode&O_DIR)!=0;
    if(!mounted) { errno=ENODEV;return -1; }
    if((mode&O_ACCMODE)!=O_RDONLY || (mode&(O_CREAT|O_TRUNC|O_APPEND))) { errno=EROFS;return -1; }
    if(canonical(path,name)) return -1;
    index=Re4Pack_Find(mounted,name);
    if(directory) {
        if(index>=0) { errno=ENOTDIR;return -1; }
        if(!has_directory(name)) { errno=ENOENT;return -1; }
    } else if(index<0) { errno=has_directory(name)?EISDIR:ENOENT;return -1; }
    for(i=0;i<FD_COUNT;++i) if(!handles[i].used) {
        Handle *h=&handles[i];memset(h,0,sizeof(*h));
        generation=(generation+1u)&0x03ffffffu;if(!generation) generation=1;
        h->token=(int)(generation<<5|i);h->used=1;h->index=index;h->directory=directory;
        if(directory && *name) { strcpy(h->prefix,name);strcat(h->prefix,"/"); }
        return h->token;
    }errno=EMFILE;return -1;
}
int fs_close(file_t fd) { Handle *h=get(fd);if(!h)return -1;if(h->mapped)Re4Memory_Free(h->mapped);memset(h,0,sizeof(*h));return 0; }
ssize_t fs_read(file_t fd,void *out,size_t bytes) {
    Handle *h=get(fd);int n;
    if(!h)return -1;
    if(h->directory) { errno=EISDIR;return -1; }
    if(!out && bytes) { errno=EINVAL;return -1; }
    if(bytes>INT_MAX) bytes=INT_MAX;
    n=Re4Pack_Read(mounted,(unsigned)h->index,h->position,out,(uint32_t)bytes);
    if(n<0) { errno=EIO;return -1; }
    h->position+=(uint32_t)n;return n;
}
ssize_t fs_write(file_t fd,const void *input,size_t bytes) { (void)input;(void)bytes;if(!get(fd))return -1;errno=EROFS;return -1; }
off_t fs_seek(file_t fd,off_t offset,int whence) {
    Handle *h=get(fd);int64_t base,next;
    if(!h)return -1;
    if(h->directory) { errno=EISDIR;return -1; }
    if(whence==SEEK_SET) base=0;
    else if(whence==SEEK_CUR) base=h->position;
    else if(whence==SEEK_END) base=Re4Pack_Size(mounted,(unsigned)h->index);
    else { errno=EINVAL;return -1; }
    if(offset>INT_MAX || offset<-(int64_t)INT_MAX || (next=base+(int64_t)offset)<0 || next>INT_MAX) { errno=EINVAL;return -1; }
    h->position=(uint32_t)next;return (off_t)next;
}
off_t fs_tell(file_t fd) { Handle *h=get(fd);return h?(off_t)h->position:(off_t)-1; }
int64_t fs_total64(file_t fd) { Handle *h=get(fd);if(!h)return -1;if(h->directory){errno=EISDIR;return -1;}return Re4Pack_Size(mounted,(unsigned)h->index); }
ssize_t fs_total(file_t fd) { return (ssize_t)fs_total64(fd); }
const dirent_t *fs_readdir(file_t fd) {
    Handle *h=get(fd);size_t prefix;
    if(!h)return NULL;
    if(!h->directory) { errno=ENOTDIR;return NULL; }
    prefix=strlen(h->prefix);
    while(h->cursor<mounted->files) {
        unsigned index=h->cursor++;const char *full=Re4Pack_Name(mounted,index),*p,*end;size_t n;
        if(strncmp(full,h->prefix,prefix)) continue;
        p=full+prefix;end=strchr(p,'/');n=end?(size_t)(end-p):strlen(p);
        if(!n || n>=sizeof(h->entry.name)) { errno=EIO;return NULL; }
        if(end && strlen(h->entry.name)==n && !memcmp(h->entry.name,p,n) && h->entry.size==-1) continue;
        memset(&h->entry,0,sizeof(h->entry));memcpy(h->entry.name,p,n);
        h->entry.size=end?-1:(int)Re4Pack_Size(mounted,index);return &h->entry;
    }errno=0;return NULL;
}
int fs_rewinddir(file_t fd) { Handle *h=get(fd);if(!h)return -1;if(!h->directory){errno=ENOTDIR;return -1;}h->cursor=0;memset(&h->entry,0,sizeof(h->entry));return 0; }
int Re4FS_FStat(file_t fd,struct stat *st) {
    Handle *h=get(fd);if(!h)return -1;if(!st){errno=EINVAL;return -1;}
    memset(st,0,sizeof(*st));st->st_mode=(h->directory?S_IFDIR:S_IFREG)|0444;st->st_nlink=1;
    if(!h->directory)st->st_size=(off_t)Re4Pack_Size(mounted,(unsigned)h->index);
    return 0;
}
int fs_stat(const char *path,struct stat *st,int flags) {
    file_t fd;int result;(void)flags;
    fd=fs_open(path,O_RDONLY);if(fd<0 && errno==EISDIR)fd=fs_open(path,O_RDONLY|O_DIR);
    if(fd<0)return -1;
    result=Re4FS_FStat(fd,st);fs_close(fd);return result;
}
void *fs_mmap(file_t fd) {
    Handle *h=get(fd);uint32_t size,at;uint8_t *buffer;
    if(!h)return NULL;
    if(h->directory){errno=EISDIR;return NULL;}
    if(h->mapped)return h->mapped;
    size=Re4Pack_Size(mounted,(unsigned)h->index);
    if(!size){errno=EINVAL;return NULL;}
    /* Match the KOS/3DS mapping contract: callers may use word/SIMD reads
       near the final record, so keep a small zeroed guard after file data. */
    if(size>UINT32_MAX-32u){errno=ENOMEM;return NULL;}
    buffer=(uint8_t *)Re4Memory_Alloc((size_t)size+32u,32);
    if(!buffer)return NULL;
    memset(buffer+size,0,32u);
    for(at=0;at<size;) {
        uint32_t count=size-at;
        int n;
        if(count>65536u)count=65536u;
        n=Re4Pack_Read(mounted,(unsigned)h->index,at,buffer+at,count);
        if(n!=(int)count){Re4Memory_Free(buffer);errno=EIO;return NULL;}
        at+=count;
    }
    h->mapped=buffer;h->mapped_size=size;
    return buffer;
}
int fs_ioctl(file_t fd,int command,const void *argument) { (void)command;(void)argument;if(!get(fd))return -1;errno=ENOTTY;return -1; }
