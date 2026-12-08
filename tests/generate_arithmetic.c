#include "sh2_recomp/function.h"

/* One generated function per instruction under test, each `op; rts; nop` with Rn = R1 and Rm = R2. */
int main(int argc, char **argv)
{
    if (argc != 2)
        return 1;
    FILE *out = fopen(argv[1], "w");
    if (!out)
        return 2;
    static const uint8_t bytes[] = {
        0x21, 0x2C, 0x00, 0x0B, 0x00, 0x09, /* 0x00: CMP/STR R2,R1 */
        0x31, 0x2F, 0x00, 0x0B, 0x00, 0x09, /* 0x06: ADDV R2,R1 */
        0x31, 0x2B, 0x00, 0x0B, 0x00, 0x09, /* 0x0C: SUBV R2,R1 */
        0x61, 0x2A, 0x00, 0x0B, 0x00, 0x09, /* 0x12: NEGC R2,R1 */
    };
    static const uint32_t entries[] = {0x00, 0x06, 0x0C, 0x12};
    const Sh2FunctionImage image = {.base = 0, .bytes = bytes, .size = sizeof bytes, .entries = entries, .entry_count = 4};
    const bool ok = sh2_emit_functions(out, stderr, "arithmetic_function", &image);
    return fclose(out) == 0 && ok ? 0 : 3;
}
