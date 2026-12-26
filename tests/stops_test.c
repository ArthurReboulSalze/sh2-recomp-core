/* A program stops at the same clocks whichever of its addresses are entries, and however it is cut into images. */
#include "stops_code.h"
#include "sh2_recomp/function_patterns.h"

#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

extern const Sh2FunctionCode stops_one_image, stops_many_image, stops_first_image, stops_second_image;

enum { SIZE = 0x2000, STACK = CODE + 0x1000, FROM = CODE + 0x800, TO = CODE + 0x900, COUNT = CODE + 0xa00, BUSY = CODE + 0xb00,
       RETURN = CODE + 0x1800, ROUNDS = 40, MOST = 4096 };
typedef struct {
    Sh2FunctionContext context;
    const Sh2FunctionCode *const *code;
    uint8_t ram[SIZE], guarded[SIZE / 16];
    unsigned stops, polls;
    uint64_t fuel, at[MOST];
} Machine;

/* Every so many clocks there is something to do, and then the device is done too. */
static bool service(Sh2FunctionContext *context)
{
    Machine *machine = context->user;
    if (machine->stops == MOST)
        return false;
    machine->at[machine->stops++] = context->pending_cost;
    machine->ram[BUSY - CODE] = 0;
    context->fuel = machine->fuel;
    return true;
}

static bool idle_poll(Sh2FunctionContext *context, uint32_t address, unsigned size, uint32_t mask, bool wait_while_zero)
{
    Machine *machine = context->user;
    ++machine->polls;
    return address == BUSY && size == 1 && mask == 1 && !wait_while_zero && machine->ram[BUSY - CODE];
}

static Sh2Function resolve(void *user, uint32_t address)
{
    const Machine *machine = user;
    for (unsigned i = 0; machine->code[i]; ++i) {
        const Sh2Function found = sh2_function_lookup(machine->code[i], address);
        if (found)
            return found;
    }
    return NULL;
}

static bool run(Machine *machine, const Sh2FunctionCode *const *code, uint64_t fuel, uint32_t mirror)
{
    memset(machine, 0, sizeof(*machine));
    machine->code = code;
    machine->fuel = fuel;
    for (unsigned i = 0; i < 12; ++i)
        machine->ram[FROM - CODE + i] = (uint8_t)(3 * i + 1);
    Sh2FunctionContext *context = &machine->context;
    *context = (Sh2FunctionContext){.pc = CODE | mirror, .fuel = fuel, .service = service, .idle_poll = idle_poll, .resolve = resolve,
                                    .user = machine,
                                    .mapped = {{.clear_bits = MIRROR, .base = CODE, .decoded_size = SIZE, .backing_mask = SIZE - 1,
                                                .read = machine->ram, .write = machine->ram, .code_words = machine->guarded}}};
    uint32_t *r = context->registers.r;
    r[7] = ROUNDS;
    r[8] = TO;
    r[9] = FROM;
    r[11] = COUNT;
    r[13] = BUSY;
    r[15] = STACK;
    context->registers.pr = RETURN;
    Sh2FunctionResult result = SH2_FUNCTION_RETURNED;
    while (result == SH2_FUNCTION_RETURNED && context->pc != RETURN) {
        const Sh2Function entry = resolve(machine, context->pc);
        if (!entry)
            return false;
        result = sh2_function_finish_tails(context, entry(context));
    }
    return result == SH2_FUNCTION_RETURNED && !context->goes_on && r[10] == ROUNDS + 3 * (ROUNDS / 2) && r[15] == STACK &&
           machine->ram[COUNT - CODE + 3] == ROUNDS && !memcmp(machine->ram + TO - CODE, machine->ram + FROM - CODE, 12);
}

int main(void)
{
    static const Sh2FunctionCode *const one[] = {&stops_one_image, NULL}, *const many[] = {&stops_many_image, NULL},
                                *const parts[] = {&stops_first_image, &stops_second_image, NULL};
    static Machine expected, other;
    unsigned polls = 0;
    for (uint64_t fuel = 5; fuel < 400; fuel += 13) {
        for (unsigned i = 0; i < 4; ++i) {
            const uint32_t mirror = i & 1 ? MIRROR : 0;
            CHECK(run(&expected, one, fuel, mirror) && expected.stops > 10);
            polls += expected.polls;
            CHECK(run(&other, i & 2 ? parts : many, fuel, mirror));
            CHECK(other.context.pending_cost == expected.context.pending_cost && other.polls == expected.polls);
            CHECK(other.context.pending_instructions == expected.context.pending_instructions && other.stops == expected.stops);
            for (unsigned j = 0; j < other.stops; ++j)
                CHECK(other.at[j] == expected.at[j]);
        }
    }

    CHECK(polls > 100);

    CHECK(sh2_function_goes_on(CODE, CODE + 2) && !sh2_function_goes_on(CODE, CODE) && !sh2_function_goes_on(CODE + 2, CODE));
    CHECK(sh2_function_goes_on(CODE | MIRROR, CODE + 2) && !sh2_function_goes_on(CODE + 2, CODE | MIRROR));

    /* The two patterns, for those who interpret. */
    static const uint8_t wait[] = {0x60, 0xd0, 0xc8, 0x01, 0x8b, 0xfc}, word_wait[] = {0x61, 0x21, 0x61, 0x1d, 0x21, 0x18, 0x8d, 0xfb, 0x00, 0x09};
    static const uint8_t counting[] = {0x60, 0xd0, 0xc8, 0x01, 0x8f, 0xfc, 0x71, 0x01};
    Sh2IdlePoll poll;
    CHECK(sh2_function_idle_poll(wait, 4, &poll) && poll.address == 13 && poll.size == 1 && poll.mask == 1 && !poll.wait_while_zero);
    CHECK(sh2_function_idle_poll(word_wait, 6, &poll) && poll.address == 2 && poll.size == 2 && poll.mask == 0xffff && poll.wait_while_zero);
    CHECK(!sh2_function_idle_poll(counting, 4, &poll) && !sh2_function_idle_poll(wait, 2, &poll));
    uint8_t copy[SH2_BYTE_COPY_BYTES];
    for (unsigned i = 0; i < SH2_BYTE_COPY_BYTES; ++i)
        copy[i] = (uint8_t)(stops_code[COPY / 2 + i / 2] >> (i & 1 ? 0 : 8));
    CHECK(sh2_function_byte_copy(copy));
    ++copy[SH2_BYTE_COPY_BYTES - 1];
    CHECK(!sh2_function_byte_copy(copy));
    return 0;
}
