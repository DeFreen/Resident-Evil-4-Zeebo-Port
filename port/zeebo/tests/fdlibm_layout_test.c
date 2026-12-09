/* Compiled against the generated fdlibm header, not a host math substitute. */
#include <stddef.h>
#include <stdio.h>
#include "fdlibm.h"
typedef char FloatWord32[(sizeof(re4_fd_uint32_t)==4)?1:-1];
typedef char DoubleMSWOffset[(offsetof(ieee_double_shape_type,parts.msw)==4)?1:-1];
typedef char DoubleLSWOffset[(offsetof(ieee_double_shape_type,parts.lsw)==0)?1:-1];
int main(void) {
    ieee_double_shape_type bits;
    re4_fd_uint32_t high,low,word;double number;
    bits.value=1.0;
    if(bits.parts.msw!=0x3ff00000u || bits.parts.lsw) return 1;
    EXTRACT_WORDS(high,low,1.0);
    if(high!=0x3ff00000u || low) return 2;
    INSERT_WORDS(number,0x40080000u,0);
    if(number!=3.0) return 3;
    GET_FLOAT_WORD(word,1.0f);
    if(word!=0x3f800000u) return 4;
    puts("PASS generated fdlibm: 32-bit words, little-endian double, extract/insert and float bit layout");return 0;
}
