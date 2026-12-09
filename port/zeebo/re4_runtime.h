#ifndef RE4_ZEEBO_RUNTIME_H
#define RE4_ZEEBO_RUNTIME_H
#include <stddef.h>
#include <stdint.h>
#define RE4_ZEEBO_DATA "fs:/mod/re4_zeebo/data/game.zpk"
#define RE4_ZEEBO_LOG "fs:/card0/log/re4_zeebo.log"
#define RE4_ZEEBO_RAM_LIMIT (32u * 1024u * 1024u)
#define RE4_ZEEBO_BLOCK_SIZE 65536u
#define RE4_ZEEBO_INDEX_LIMIT (1024u * 1024u)
#ifdef __cplusplus
extern "C" {
#endif
void Re4Zeebo_Log(const char *text);
uint32_t Re4Zeebo_Milliseconds(void);
void *Re4Zeebo_Alloc(size_t bytes);
void Re4Zeebo_Free(void *memory);
/* No engine entry is fabricated: the first target validates the real platform
   services before the recovered game/KOS adapter is linked. */
#ifdef __cplusplus
}
#endif
#endif
