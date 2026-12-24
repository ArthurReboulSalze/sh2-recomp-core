#ifndef LIVE_WORDS_CODE_H
#define LIVE_WORDS_CODE_H

#include "sh2_recomp/function.h"

enum { CODE = 0x06000000, MIRROR = 0x20000000, NOP = 0x0009, RTS = 0x000b };
enum {
    FALL = CODE, FALL_SITE = CODE + 0x02,          /* reached from the instruction before it */
    ENTRY_SITE = CODE + 0x0c,                      /* a function's first word */
    TEST = CODE + 0x16, TEST_SITE = CODE + 0x18,   /* only the opcode byte of BF changes */
    SLOT = CODE + 0x26, SLOT_SITE = CODE + 0x28,   /* in the delay slot of RTS */
    JUMP = CODE + 0x2a,                            /* BRA to FALL_SITE */
    CALL = CODE + 0x2e, CALL_SITE = CODE + 0x30,   /* BSR ENTRY_SITE or NOP */
    WAIT = CODE + 0x3a, WAIT_SITE = CODE + 0x3e,   /* a polling loop whose branch changes */
    PLAIN_WAIT = CODE + 0x44,                      /* the same loop, unchanging */
    PATCH = CODE + 0x4e, PATCH_SITE = CODE + 0x50, /* the store before the site writes it */
    HOP = CODE + 0x5c, HOP_SITE = CODE + 0x5e      /* JMP to the literal ENTRY_SITE or NOP */
};

static const uint16_t live_code[] = {
    0xe001, 0x0009, 0x0009, 0x7010, 0x000b, 0x0009,                 /* 00 mov #1,r0; SITE; nop; add #16,r0; rts; nop */
    0x0009, 0x7001, 0x7002, 0x000b, 0x7004,                         /* 0c SITE; add #1,r0; add #2,r0; rts; add #4,r0 */
    0x2008, 0x8b02, 0xe110, 0x000b, 0x0009, 0xe120, 0x000b, 0x0009, /* 16 tst r0,r0; SITE; mov #16,r1; rts; nop; mov #32,r1; rts; nop */
    0x000b, 0x7001,                                                 /* 26 rts; SITE */
    0xafea, 0x0009,                                                 /* 2a bra FALL_SITE; nop */
    0x4f22, 0xbfec, 0x0009, 0x4f26, 0x000b, 0x0009,                 /* 2e sts.l pr,@-r15; SITE; nop; lds.l @r15+,pr; rts; nop */
    0x6040, 0x2008, 0x89fc, 0x000b, 0x0009,                         /* 3a mov.b @r4,r0; tst r0,r0; SITE; rts; nop */
    0x6040, 0x2008, 0x89fc, 0x000b, 0x0009,                         /* 44 the same */
    0x2211, 0x0009, 0x0009, 0x7010, 0x000b, 0x0009,                 /* 4e mov.w r1,@r2; SITE; nop; add #16,r0; rts; nop */
    0x0009,
    0xd102, 0x412b, 0x0009, 0x7020, 0x000b, 0x0009, 0x0600, 0x000c  /* 5c mov.l LITERAL,r1; SITE; nop; add #32,r0; rts; nop; LITERAL */
};

#endif
