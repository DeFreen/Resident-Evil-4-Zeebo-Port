#include "re4_package.h"
#include "miniz.h"
#include <string.h>
#define FILE_REC 216u
#define BLOCK_REC 20u
typedef char Re4InflaterBudget[(sizeof(tinfl_decompressor)<=16384u)?1:-1];
static uint32_t u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
uint32_t Re4Pack_CRC32(const void *data, uint32_t bytes) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t c = 0xffffffffu, i;
    while (bytes--) { c ^= *p++; for (i=0;i<8;++i) c=(c>>1)^(0xedb88320u & (0u-(c&1u))); }
    return c ^ 0xffffffffu;
}
static int fail(Re4Pack *p, const char *why) {
    strncpy(p->error, why, sizeof(p->error)-1); p->error[sizeof(p->error)-1]=0;
    return -1;
}
static const uint8_t *file_rec(Re4Pack *p, unsigned n) { return p->index+n*FILE_REC; }
static const uint8_t *block_rec(Re4Pack *p, unsigned n) { return p->index+p->block_table+n*BLOCK_REC; }
void Re4Pack_Close(Re4Pack *p) {
    if (!p) return;
    Re4Zeebo_Free(p->index); Re4Zeebo_Free(p->compressed); Re4Zeebo_Free(p->decoded);
    Re4Zeebo_Free(p->inflater);p->inflater=NULL;
    p->index=p->compressed=p->decoded=NULL; p->files=p->blocks=0;
}
int Re4Pack_Open(Re4Pack *p, const Re4PackIO *io) {
    uint8_t h[64]; uint32_t fbytes,bbytes,i,next_block=0;
    memset(p,0,sizeof(*p)); p->cached_block=0xffffffffu;
    if (!io || !io->read_at || io->size>0x7fffffffu || io->size<64) return fail(p,"Invalid package IO/size");
    p->io=*io;
    if (io->read_at(io->context,0,h,64)!=64) return fail(p,"Cannot read ZPK header");
    if (memcmp(h,"R4ZPK001",8) || u32(h+8)!=1 || u32(h+12)!=64 ||
        u32(h+16)!=RE4_ZEEBO_BLOCK_SIZE || u32(h+40)!=FILE_REC || u32(h+44)!=BLOCK_REC ||
        u32(h+48)!=0 || u32(h+56)!=0 || u32(h+60)!=0) return fail(p,"Unsupported ZPK format");
    p->files=u32(h+20);p->blocks=u32(h+24);
    if (p->files>4096 || p->blocks>32768) return fail(p,"ZPK index count limit");
    fbytes=p->files*FILE_REC;bbytes=p->blocks*BLOCK_REC;
    p->index_bytes=fbytes+bbytes; p->block_table=fbytes;
    p->data_offset=u32(h+36);
    if (p->index_bytes>RE4_ZEEBO_INDEX_LIMIT || u32(h+28)!=64 || u32(h+32)!=64+fbytes ||
        p->data_offset!=64+p->index_bytes || p->data_offset>io->size) return fail(p,"ZPK index/budget bounds");
    p->index=(uint8_t *)Re4Zeebo_Alloc(p->index_bytes ? p->index_bytes : 1);
    p->compressed=(uint8_t *)Re4Zeebo_Alloc(RE4_ZEEBO_BLOCK_SIZE);
    p->decoded=(uint8_t *)Re4Zeebo_Alloc(RE4_ZEEBO_BLOCK_SIZE);
    p->inflater=Re4Zeebo_Alloc(sizeof(tinfl_decompressor));
    if (!p->index || !p->compressed || !p->decoded || !p->inflater) goto no_memory;
    if (io->read_at(io->context,64,p->index,p->index_bytes)!=(int)p->index_bytes ||
        Re4Pack_CRC32(p->index,p->index_bytes)!=u32(h+52)) goto bad_index;
    for (i=0;i<p->blocks;++i) {
        const uint8_t *b=block_rec(p,i);
        uint32_t at=u32(b),stored=u32(b+4),raw=u32(b+8),codec=u32(b+16);
        if (at<p->data_offset || at>io->size || !stored || stored>RE4_ZEEBO_BLOCK_SIZE ||
            stored>io->size-at || !raw || raw>RE4_ZEEBO_BLOCK_SIZE || codec>1 ||
            (!codec && stored!=raw)) goto bad_index;
    }
    for (i=0;i<p->files;++i) {
        const uint8_t *f=file_rec(p,i); const char *name=(const char *)(f+24);
        uint32_t first=u32(f+4),count=u32(f+8),size=u32(f+12),j,remaining=size;
        if (!memchr(name,0,192) || !*name || name[0]=='/' || strstr(name,"..") ||
            first!=next_block || first>p->blocks || count>p->blocks-first || count!=(size/RE4_ZEEBO_BLOCK_SIZE+(size%RE4_ZEEBO_BLOCK_SIZE!=0)) ||
            u32(f+20)!=0 || (i && strcmp((const char *)file_rec(p,i-1)+24,name)>=0)) goto bad_index;
        for (j=0;j<count;++j) {
            uint32_t expected=remaining>RE4_ZEEBO_BLOCK_SIZE?RE4_ZEEBO_BLOCK_SIZE:remaining;
            if (u32(block_rec(p,first+j)+8)!=expected) goto bad_index;
            remaining-=expected;
        }
        next_block+=count;
    }
    if (next_block!=p->blocks) goto bad_index;
    return 0;
no_memory: Re4Pack_Close(p); return fail(p,"ZPK allocation failed within budget");
bad_index: Re4Pack_Close(p); return fail(p,"Corrupt ZPK index or block bounds");
}
int Re4Pack_Find(Re4Pack *p, const char *path) {
    char name[192]; unsigned n=0; int lo=0,hi=(int)p->files-1;
    if (!p->index || !path) return -1;
    if (!strncmp(path,"/cd/",4)) path+=4;
    while (*path=='/') ++path;
    while (*path && n<sizeof(name)-1) {
        unsigned c=(unsigned char)*path++;
        if (c=='\\') c='/';
        if (c=='-') c='_';
        if (c>='A' && c<='Z') c+='a'-'A';
        name[n++]=(char)c;
    }
    if (*path || !n) return -1;
    name[n]=0;
    while (lo<=hi) {
        int mid=lo+(hi-lo)/2,c=strcmp(name,(const char *)file_rec(p,(unsigned)mid)+24);
        if (!c) return mid;
        if (c<0) hi=mid-1; else lo=mid+1;
    }
    return -1;
}
uint32_t Re4Pack_Size(Re4Pack *p, unsigned file) { return file<p->files?u32(file_rec(p,file)+12):0; }
const char *Re4Pack_Name(const Re4Pack *p,unsigned file) { return p && p->index && file<p->files?(const char *)(p->index+file*FILE_REC+24):NULL; }
int Re4Pack_Read(Re4Pack *p, unsigned file, uint32_t position, void *out, uint32_t bytes) {
    uint8_t *dest=(uint8_t *)out; uint32_t done=0,size,first;
    if (!p->index || file>=p->files || (!out && bytes)) return fail(p,"Invalid ZPK read");
    size=Re4Pack_Size(p,file); first=u32(file_rec(p,file)+4);
    if (position>=size) return 0;
    if (bytes>size-position) bytes=size-position;
    while (done<bytes) {
        uint32_t id=first+position/RE4_ZEEBO_BLOCK_SIZE,within=position%RE4_ZEEBO_BLOCK_SIZE;
        const uint8_t *b=block_rec(p,id);
        uint32_t stored=u32(b+4),raw=u32(b+8),take=raw-within;
        if (p->cached_block!=id) {
            p->cached_block=0xffffffffu;
            if (p->io.read_at(p->io.context,u32(b),p->compressed,stored)!=(int)stored) return fail(p,"Short ZPK block read");
            if (!u32(b+16)) memcpy(p->decoded,p->compressed,raw);
            else {
                tinfl_decompressor *d=(tinfl_decompressor *)p->inflater;
                size_t input_size=stored,output_size=raw;
                tinfl_init(d);
                if (tinfl_decompress(d,p->compressed,&input_size,p->decoded,p->decoded,&output_size,
                                     TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF)!=TINFL_STATUS_DONE ||
                    output_size!=raw || input_size!=stored) return fail(p,"ZPK inflate failed");
            }
            if (Re4Pack_CRC32(p->decoded,raw)!=u32(b+12)) return fail(p,"ZPK block CRC mismatch");
            p->cached_block=id;
        }
        if (take>bytes-done) take=bytes-done;
        memcpy(dest+done,p->decoded+within,take);done+=take;position+=take;
    }
    return (int)done;
}
