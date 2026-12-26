#ifndef SH2_RECOMP_FUNCTION_H
#define SH2_RECOMP_FUNCTION_H

#include "sh2_recomp/function_graph.h"

#include <stdio.h>

typedef struct {
    uint32_t r[16], sr, gbr, vbr, pr, mach, macl;
} Sh2FunctionRegisters;

typedef enum {
    SH2_FUNCTION_RETURNED, SH2_FUNCTION_EXIT, SH2_FUNCTION_FAULT, SH2_FUNCTION_TAIL, SH2_FUNCTION_RESTART,
    SH2_FUNCTION_UNIMPLEMENTED
} Sh2FunctionResult;

typedef struct Sh2FunctionContext Sh2FunctionContext;
typedef struct Sh2FunctionCode Sh2FunctionCode;
typedef Sh2FunctionResult (*Sh2Function)(Sh2FunctionContext *context);

typedef struct {
    uint32_t clear_bits, base, decoded_size, backing_mask;
    const uint8_t *read;
    uint8_t *write;
    const uint8_t *code_words;
} Sh2FunctionMemory;

struct Sh2FunctionContext {
    Sh2FunctionRegisters registers;
    /* Architectural resume or failure address. Generated bodies publish it
       at safepoints and transfers, with straight-line PCs kept in code. */
    uint32_t pc;
    /* Set on an unbound transfer alongside the source in pc. */
    uint32_t unbound_target;
    /* A failed delay-slot instruction resumes before that instruction, with
       the branch's already-computed destination still pending. */
    uint32_t fault_delay_target;
    bool has_unbound_target, sleeping, fault_delay_pending;
    /* A successful memory callback may request a handover. The generated
       instruction finishes writeback/flags and retires before leaving. */
    bool exit_after_instruction;
    uint64_t fuel, pending_cost, pending_instructions;
    bool (*service)(Sh2FunctionContext *context);
    bool (*memory)(void *user, uint32_t address, unsigned size, bool write, uint32_t *value);
    Sh2Function (*resolve)(void *user, uint32_t address);
    void (*tail_transfer)(void *user, const Sh2FunctionCode *from, uint32_t source, uint32_t destination);
    bool (*restart_transfer)(void *user, const Sh2FunctionCode *from, uint32_t source, uint32_t destination);
    Sh2FunctionMemory mapped[3];
    Sh2Function next;
    void *user;
    /* Return true when this read-only predicate can only change at a
       scheduler boundary. The emitter will re-read after servicing it. */
    bool (*idle_poll)(Sh2FunctionContext *context, uint32_t address, unsigned size, uint32_t mask,
                      bool wait_while_zero);
    /* The storing instruction, set before memory() handles a store. pc stays the last published address. */
    uint32_t access_pc;
    /* The body is entered where there is no safepoint: see sh2_function_goes_on(). Set right before that, and cleared by the body. */
    bool goes_on;
};

/* Safepoints follow from the program alone: one lies where a call arrives, and one at the target of a branch or jump that does not go
   forward. A jump forward, a return, and running on into the next instruction have none, also where a function begins there. So a
   program stops at the same clocks whichever of its addresses are entries. */
static inline bool sh2_function_goes_on(uint32_t source, uint32_t target)
{
    const uint32_t area = UINT32_C(0xe0000000); /* The same memory, cached or not. */
    return (target & ~area) > (source & ~area);
}

static inline Sh2FunctionResult sh2_function_finish_tails(Sh2FunctionContext *context, Sh2FunctionResult result)
{
    while (result == SH2_FUNCTION_TAIL)
        result = context->next(context);
    return result;
}

static inline bool sh2_function_mapped_read(const Sh2FunctionContext *context, uint32_t address,
                                             unsigned width, uint32_t *value)
{
    for (size_t i = 0; i < sizeof(context->mapped) / sizeof(*context->mapped); ++i) {
        const Sh2FunctionMemory *range = &context->mapped[i];
        const uint32_t decoded = (address & ~range->clear_bits) - range->base;
        if (decoded >= range->decoded_size)
            continue;
        const uint8_t *bytes = range->read + (decoded & range->backing_mask);
        if (width == 1)
            *value = bytes[0];
        else if (width == 2)
            *value = (uint32_t)bytes[0] << 8 | bytes[1];
        else
            *value = (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
        return true;
    }
    return false;
}

static inline bool sh2_function_mapped_write(const Sh2FunctionContext *context, uint32_t address,
                                              unsigned width, uint32_t value)
{
    for (size_t i = 0; i < sizeof(context->mapped) / sizeof(*context->mapped); ++i) {
        const Sh2FunctionMemory *range = &context->mapped[i];
        const uint32_t decoded = (address & ~range->clear_bits) - range->base;
        if (decoded >= range->decoded_size || !range->write)
            continue;
        const uint32_t offset = decoded & range->backing_mask;
        if (range->code_words) {
            /* An aligned width of four or less fits in one byte of this map. */
            const unsigned mask = (width == 4 ? 3u : 1u) << ((offset >> 1) & 7);
            if (range->code_words[offset >> 4] & mask)
                return false;
        }
        uint8_t *bytes = range->write + offset;
        if (width == 4) {
            bytes[0] = (uint8_t)(value >> 24);
            bytes[1] = (uint8_t)(value >> 16);
            bytes[2] = (uint8_t)(value >> 8);
            bytes[3] = (uint8_t)value;
        } else if (width == 2) {
            bytes[0] = (uint8_t)(value >> 8);
            bytes[1] = (uint8_t)value;
        } else {
            bytes[0] = (uint8_t)value;
        }
        return true;
    }
    return false;
}

typedef struct {
    uint32_t pc;
    Sh2Function execute;
} Sh2FunctionEntry;

typedef struct {
    uint32_t offset, size;
} Sh2FunctionCodeRange;

/* An instruction the body reads from guest memory each time it runs. That memory must be mapped. */
typedef struct {
    uint32_t offset;
    uint16_t mask;          /* The bits that change. The others identify the module like any code. */
    uint16_t value_count;
    const uint16_t *values; /* The words the body can execute. */
} Sh2FunctionLiveWord;

struct Sh2FunctionCode {
    uint32_t base, size, alias_mask;
    uint64_t hash, code_hash;
    uint32_t first_entry, index_words;
    const Sh2Function *index;
    const Sh2FunctionCodeRange *code;
    size_t code_count;
    const Sh2FunctionLiveWord *live; /* Sorted by offset, all within code. */
    size_t live_count;
};

static inline Sh2Function sh2_function_lookup(const Sh2FunctionCode *code, uint32_t pc)
{
    const uint32_t offset = (pc & ~code->alias_mask) - code->first_entry;
    return !(offset & 1) && (offset >> 1) < code->index_words ? code->index[offset >> 1] : NULL;
}

static inline Sh2Function sh2_function_lookup_or_resolve(const Sh2FunctionCode *code,
                                                          Sh2FunctionContext *context, uint32_t pc)
{
    const Sh2Function local = sh2_function_lookup(code, pc);
    if (local)
        return local;
    return context->resolve ? context->resolve(context->user, pc) : NULL;
}

static inline uint64_t sh2_function_hash_bytes(uint64_t hash, const uint8_t *bytes, size_t length)
{
    for (size_t i = 0; i < length; ++i)
        hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash;
}

#define SH2_FUNCTION_HASH_SEED UINT64_C(14695981039346656037)

/* One big-endian word without the bits of ignore. */
static inline uint64_t sh2_function_hash_word(uint64_t hash, const uint8_t *bytes, uint16_t ignore)
{
    const uint8_t kept[2] = {(uint8_t)(bytes[0] & ~(ignore >> 8)), (uint8_t)(bytes[1] & ~ignore)};
    return sh2_function_hash_bytes(hash, kept, 2);
}

/* Live bits are not part of a module's identity. sh2_function_live_valid checks what they hold. */
static inline uint64_t sh2_function_code_hash(const Sh2FunctionCode *code, const uint8_t *bytes)
{
    uint64_t hash = SH2_FUNCTION_HASH_SEED;
    size_t live = 0;
    for (size_t i = 0; i < code->code_count; ++i) {
        uint32_t at = code->code[i].offset;
        const uint32_t end = at + code->code[i].size;
        for (; live < code->live_count && code->live[live].offset < end; ++live) {
            const uint32_t word = code->live[live].offset;
            hash = sh2_function_hash_bytes(hash, bytes + at, word - at);
            hash = sh2_function_hash_word(hash, bytes + word, code->live[live].mask);
            at = word + 2;
        }
        hash = sh2_function_hash_bytes(hash, bytes + at, end - at);
    }
    return hash;
}

static inline const Sh2FunctionLiveWord *sh2_function_live_at(const Sh2FunctionCode *code, uint32_t offset)
{
    size_t first = 0, last = code->live_count;
    while (first < last) {
        const size_t mid = first + (last - first) / 2;
        if (code->live[mid].offset == offset)
            return &code->live[mid];
        if (code->live[mid].offset < offset)
            first = mid + 1;
        else
            last = mid;
    }
    return NULL;
}

static inline bool sh2_function_live_allows(const Sh2FunctionLiveWord *live, uint16_t word)
{
    for (unsigned i = 0; i < live->value_count; ++i)
        if (live->values[i] == word)
            return true;
    return false;
}

/* Whether every live word holds a value the module can execute. */
static inline bool sh2_function_live_valid(const Sh2FunctionCode *code, const uint8_t *bytes)
{
    for (size_t i = 0; i < code->live_count; ++i) {
        const uint8_t *word = bytes + code->live[i].offset;
        if (!sh2_function_live_allows(&code->live[i], (uint16_t)((uint16_t)word[0] << 8 | word[1])))
            return false;
    }
    return true;
}

#ifdef __cplusplus
extern "C" {
#endif
/* Compile the proven subset of an image. Unsupported operations and
   unresolved transfers produce an address-bearing diagnostic. */
bool sh2_emit_functions(FILE *out, FILE *errors, const char *name, const Sh2FunctionImage *image);
#ifdef __cplusplus
}
#endif

#endif
