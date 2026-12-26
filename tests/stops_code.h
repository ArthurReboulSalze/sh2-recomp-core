#ifndef STOPS_CODE_H
#define STOPS_CODE_H

#include "sh2_recomp/function.h"

/* One program, compiled with different entries and once as two images. Calls, branches both ways, a wait and a byte copy. */
enum { CODE = 0x06000000, MIRROR = 0x20000000, SECOND = 0x1e, COPY = 0x38 };
static const uint16_t stops_code[] = {
    0x4f22, 0x6483, 0x6593, 0xe60c,                 // 00 sts.l pr,@-r15; 02 mov r8,r4; mov r9,r5; mov #12,r6
    0xb016, 0x0009, 0xb011, 0x0009,                 // 08 bsr 38; nop; bsr 32; nop
    0x61b2, 0x7101, 0x2b12,                         // 10 count one up at r11
    0x6073, 0xc801, 0x8900, 0x7a03,                 // 16 mov r7,r0; tst #1,r0; bt 1e; add #3,r10
    0xe001, 0x2d00,                                 // 1e mov #1,r0; mov.b r0,@r13: busy
    0x60d0, 0xc801, 0x8bfc,                         // 22 mov.b @r13,r0; tst #1,r0; bf 22
    0x4710, 0x8bea, 0x4f26, 0x000b, 0x0009,         // 28 dt r7; bf 02; lds.l @r15+,pr; rts; nop
    0x7a01, 0x000b, 0x0009,                         // 32 add #1,r10; rts; nop
    0x6143, 0x6053, 0x6263, 0x6304, 0x2130, 0x4210, // 38 a byte copy
    0x8ffb, 0x7101, 0x000b, 0x0009
};
enum { WORDS = sizeof(stops_code) / sizeof(*stops_code) };

#endif
