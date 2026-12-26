#include "live_words_code.h"

#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

extern const Sh2FunctionCode live_words_image;

enum { SIZE = 0x10000, RETURN = 0x06000800, STACK = CODE + 0x1000 };
static uint8_t ram[SIZE], guarded[SIZE / 16];
static unsigned polls;

typedef struct {
    Sh2FunctionContext context;
    uint32_t written, access_pc;
} Machine;

static void put(uint32_t address, uint16_t word)
{
    ram[address - CODE] = (uint8_t)(word >> 8);
    ram[address - CODE + 1] = (uint8_t)word;
}

static bool memory(void *user, uint32_t address, unsigned size, bool write, uint32_t *value)
{
    Machine *machine = user;
    if (!write || size != 2)
        return false;
    machine->written = address;
    machine->access_pc = machine->context.access_pc;
    put(address, (uint16_t)*value);
    return true;
}

static bool service(Sh2FunctionContext *context)
{
    context->fuel = 100;
    return true;
}

static bool idle_poll(Sh2FunctionContext *context, uint32_t address, unsigned size, uint32_t mask, bool zero)
{
    (void)context; (void)address; (void)size; (void)mask; (void)zero;
    ram[0x900] ^= 0xff; // The awaited change, so that both loops end.
    ++polls;
    return true;
}

static Sh2FunctionResult run(Machine *machine, uint32_t pc)
{
    Sh2FunctionContext *context = &machine->context;
    context->registers.pr = RETURN;
    context->pc = pc;
    const Sh2Function function = sh2_function_lookup(&live_words_image, pc);
    return function ? sh2_function_finish_tails(context, function(context)) : SH2_FUNCTION_FAULT;
}

static Machine start(void)
{
    for (size_t i = 0; i < sizeof(live_code) / sizeof(*live_code); ++i)
        put(CODE + 2 * (uint32_t)i, live_code[i]);
    memset(guarded, 0, sizeof(guarded));
    Machine machine = {.context = {.fuel = 100, .service = service, .memory = memory, .idle_poll = idle_poll,
                                   .mapped = {{.clear_bits = MIRROR, .base = CODE, .decoded_size = SIZE, .backing_mask = SIZE - 1,
                                               .read = ram, .write = ram, .code_words = guarded}}}};
    machine.context.registers.r[15] = STACK;
    return machine;
}

/* What a function leaves in r0 with one word at the site, and what it retires. */
static bool result(uint32_t entry, uint32_t site, uint16_t word, uint32_t r0, uint64_t instructions, uint64_t cost)
{
    for (unsigned mirror = 0; mirror < 2; ++mirror) {
        Machine machine = start();
        put(site, word);
        machine.context.user = &machine;
        const Sh2FunctionResult out = run(&machine, entry + mirror * MIRROR);
        const Sh2FunctionContext *context = &machine.context;
        if (out != SH2_FUNCTION_RETURNED || context->pc != RETURN || context->registers.r[0] != r0 ||
            context->pending_instructions != instructions || context->pending_cost != cost) {
            fprintf(stderr, "%08x with %04x: result=%d pc=%08x r0=%x instructions=%u cost=%u\n", (unsigned)entry, (unsigned)word,
                    out, (unsigned)context->pc, (unsigned)context->registers.r[0], (unsigned)context->pending_instructions,
                    (unsigned)context->pending_cost);
            return false;
        }
    }
    return true;
}

/* A word nobody declared stops the body before it, with the same word still to run. */
static bool stops(uint32_t entry, uint32_t site, bool slot)
{
    Machine machine = start();
    put(site, 0xe07f);
    const Sh2FunctionResult out = run(&machine, entry);
    return out == SH2_FUNCTION_UNIMPLEMENTED && machine.context.pc == site && machine.context.fault_delay_pending == slot &&
           (!slot || machine.context.fault_delay_target == RETURN);
}

int main(void)
{
    // Fall through into the site, or branch to it.
    CHECK(result(FALL, FALL_SITE, NOP, 17, 6, 7));
    CHECK(result(FALL, FALL_SITE, RTS, 1, 3, 4));
    CHECK(result(JUMP, FALL_SITE, NOP, 16, 7, 9));
    CHECK(result(JUMP, FALL_SITE, RTS, 0, 4, 6));
    // The site is the function's entry. Behind RTS its second word is a slot, otherwise an instruction.
    CHECK(result(ENTRY_SITE, ENTRY_SITE, NOP, 7, 5, 6));
    CHECK(result(ENTRY_SITE, ENTRY_SITE, RTS, 1, 2, 3));
    // Another body enters through the same word.
    CHECK(result(HOP, ENTRY_SITE, RTS, 1, 5, 7));
    CHECK(result(HOP, HOP_SITE, NOP, 32, 6, 7));
    // The slot itself.
    CHECK(result(SLOT, SLOT_SITE, 0x7001, 1, 2, 3));
    CHECK(result(SLOT, SLOT_SITE, 0x7002, 2, 2, 3));
    CHECK(result(SLOT, SLOT_SITE, 0x4021, 0, 2, 3));

    // Both senses of one branch, on both conditions.
    for (unsigned i = 0; i < 4; ++i) {
        const bool zero = i & 1, on_true = i >> 1;
        Machine machine = start();
        put(TEST_SITE, on_true ? 0x8902 : 0x8b02);
        machine.context.registers.r[0] = !zero;
        CHECK(run(&machine, TEST) == SH2_FUNCTION_RETURNED);
        CHECK(machine.context.registers.r[1] == (zero == on_true ? 32u : 16u));
        CHECK(machine.context.pending_cost == (zero == on_true ? 8u : 6u));
    }

    // A call that is there or not.
    for (unsigned called = 0; called < 2; ++called) {
        Machine machine = start();
        put(CALL_SITE, called ? 0xbfec : NOP);
        CHECK(run(&machine, CALL) == SH2_FUNCTION_RETURNED && machine.context.pc == RETURN);
        CHECK(machine.context.registers.r[0] == (called ? 7u : 0u) && machine.context.registers.r[15] == STACK);
    }

    // The word is read when it runs, not when the body starts. The writer is known to the instruction.
    for (unsigned guard = 0; guard < 2; ++guard) {
        Machine machine = start();
        machine.context.user = &machine;
        machine.context.registers.r[1] = RTS;
        machine.context.registers.r[2] = PATCH_SITE;
        if (guard)
            guarded[(PATCH_SITE - CODE) >> 4] |= (uint8_t)(1u << ((PATCH_SITE - CODE) >> 1 & 7));
        CHECK(run(&machine, PATCH) == SH2_FUNCTION_RETURNED && machine.context.registers.r[0] == 0);
        CHECK(machine.written == (guard ? PATCH_SITE : 0u) && machine.access_pc == (guard ? PATCH : 0u));
    }

    // A loop is a recognized wait only if its instructions stay what they are.
    Machine machine = start();
    ram[0x900] = 0;
    machine.context.registers.r[4] = CODE + 0x900;
    CHECK(run(&machine, PLAIN_WAIT) == SH2_FUNCTION_RETURNED && polls == 1);
    machine = start();
    ram[0x900] = 1;
    machine.context.registers.r[4] = CODE + 0x900;
    CHECK(run(&machine, WAIT) == SH2_FUNCTION_RETURNED && polls == 1);

    CHECK(stops(FALL, FALL_SITE, false) && stops(ENTRY_SITE, ENTRY_SITE, false) && stops(TEST, TEST_SITE, false));
    CHECK(stops(SLOT, SLOT_SITE, true) && stops(HOP, ENTRY_SITE, false));

    // Without mapped memory there is no word to read, so nothing runs.
    machine = start();
    machine.context.mapped[0] = (Sh2FunctionMemory){0};
    CHECK(run(&machine, ENTRY_SITE) == SH2_FUNCTION_UNIMPLEMENTED && machine.context.pc == ENTRY_SITE);

    // A live word's bits are no identity, but its values are a condition. Every other bit still counts.
    start();
    const Sh2FunctionCode *code = &live_words_image;
    CHECK(code->live_count == 8 && sh2_function_code_hash(code, ram) == code->code_hash && sh2_function_live_valid(code, ram));
    put(FALL_SITE, RTS);
    put(TEST_SITE, 0x8902);
    CHECK(sh2_function_code_hash(code, ram) == code->code_hash && sh2_function_live_valid(code, ram));
    put(FALL_SITE, 0xe07f);
    CHECK(sh2_function_code_hash(code, ram) == code->code_hash && !sh2_function_live_valid(code, ram));
    put(FALL_SITE, NOP);
    put(TEST_SITE, 0x8b03);
    CHECK(sh2_function_code_hash(code, ram) != code->code_hash);
    put(TEST_SITE, 0x8b02);
    put(FALL_SITE + 2, 0x7001);
    CHECK(sh2_function_code_hash(code, ram) != code->code_hash);
    const Sh2FunctionLiveWord *site = sh2_function_live_at(code, ENTRY_SITE - CODE);
    CHECK(site && sh2_function_live_allows(site, RTS) && !sh2_function_live_allows(site, 0xe07f));
    CHECK(!sh2_function_live_at(code, ENTRY_SITE - CODE + 2));
    return 0;
}
