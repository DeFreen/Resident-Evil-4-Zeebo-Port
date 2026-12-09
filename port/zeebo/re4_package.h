#ifndef RE4_ZEEBO_PACKAGE_H
#define RE4_ZEEBO_PACKAGE_H
#include "re4_runtime.h"
typedef struct Re4PackIO {
    void *context;
    uint32_t size;
    int (*read_at)(void *context, uint32_t offset, void *out, uint32_t bytes);
} Re4PackIO;
typedef struct Re4Pack {
    Re4PackIO io;
    uint8_t *index, *compressed, *decoded;
    void *inflater;
    uint32_t files, blocks, block_table, data_offset, index_bytes;
    uint32_t cached_block;
    char error[96];
} Re4Pack;
int Re4Pack_Open(Re4Pack *pack, const Re4PackIO *io);
void Re4Pack_Close(Re4Pack *pack);
int Re4Pack_Find(Re4Pack *pack, const char *path);
uint32_t Re4Pack_Size(Re4Pack *pack, unsigned file);
const char *Re4Pack_Name(const Re4Pack *pack, unsigned file);
int Re4Pack_Read(Re4Pack *pack, unsigned file, uint32_t position, void *out, uint32_t bytes);
uint32_t Re4Pack_CRC32(const void *data, uint32_t bytes);
#endif
