#include "sh2_recomp/sh7604_dmac.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>

typedef struct {
    uint16_t words[2];
    unsigned reads, writes;
    bool stall;
} TestMemory;

static Sh2BusResult read_word(void *opaque, uint32_t address, unsigned size, uint32_t *value)
{
    TestMemory *memory = opaque;
    assert(address == 0x4012 && size == 2 && memory->reads < 2);
    *value = 0x1234u + memory->reads++;
    return SH2_BUS_OK;
}

static Sh2BusResult write_word(void *opaque, uint32_t address, unsigned size, uint32_t value)
{
    TestMemory *memory = opaque;
    assert(size == 2 && address == 0x8000 + memory->writes * 2 && memory->writes < 2);
    if (memory->stall)
        return SH2_BUS_WAIT;
    memory->words[memory->writes++] = (uint16_t)value;
    return SH2_BUS_OK;
}

enum { MAX_ACCESSES = 16, NO_STALL = MAX_ACCESSES };

typedef struct {
    struct { uint32_t address, value; bool write; } log[MAX_ACCESSES];
    unsigned accesses, stall_at, fault_at;
} BlockMemory;

static Sh2BusResult block_access(BlockMemory *memory, uint32_t address, unsigned size,
                                 uint32_t value, bool write)
{
    assert(size == 4 && !(address & 3) && memory->accesses < MAX_ACCESSES);
    if (memory->accesses == memory->fault_at)
        return SH2_BUS_FAULT;
    if (memory->accesses == memory->stall_at)
        return SH2_BUS_WAIT;
    memory->log[memory->accesses].address = address;
    memory->log[memory->accesses].value = value;
    memory->log[memory->accesses++].write = write;
    return SH2_BUS_OK;
}

static uint32_t block_value(uint32_t address)
{
    return address ^ UINT32_C(0xa5000000);
}

static Sh2BusResult read_block(void *opaque, uint32_t address, unsigned size, uint32_t *value)
{
    Sh2BusResult result = block_access(opaque, address, size, block_value(address), false);
    if (result == SH2_BUS_OK)
        *value = block_value(address);
    return result;
}

static Sh2BusResult write_block(void *opaque, uint32_t address, unsigned size, uint32_t value)
{
    return block_access(opaque, address, size, value, true);
}

static const Sh2Bus block_bus = {.read = read_block, .write = write_block};

/* Channel 0, as a program sets it up: DE and TS = 11 are always added. */
static Sh7604Dmac start_block(uint32_t source, uint32_t destination, uint32_t count, uint32_t control)
{
    Sh7604Dmac dma = {0};
    assert(sh7604_dmac_write(&dma, UINT32_C(0xffffff80), 4, source));
    assert(sh7604_dmac_write(&dma, UINT32_C(0xffffff84), 4, destination));
    assert(sh7604_dmac_write(&dma, UINT32_C(0xffffff88), 4, count));
    assert(sh7604_dmac_write(&dma, UINT32_C(0xffffff8c), 4, control | 0x0c01));
    assert(sh7604_dmac_write(&dma, UINT32_C(0xffffffb0), 4, 1));
    return dma;
}

static void check_registers(Sh7604Dmac *dma, uint32_t source, uint32_t destination, uint32_t count)
{
    uint32_t value;
    assert(sh7604_dmac_read(dma, UINT32_C(0xffffff80), 4, &value) && value == source);
    assert(sh7604_dmac_read(dma, UINT32_C(0xffffff84), 4, &value) && value == destination);
    assert(sh7604_dmac_read(dma, UINT32_C(0xffffff88), 4, &value) && value == count);
}

/* Four reads going up, then the given writes, with nothing done twice. */
static void check_unit(const BlockMemory *memory, unsigned first, uint32_t source,
                       uint32_t destination, unsigned step, unsigned writes)
{
    assert(memory->accesses == first + 4 + writes);
    for (unsigned i = 0; i < 4 + writes; ++i) {
        const bool write = i >= 4;
        const uint32_t address = write ? destination + (i - 4) * step : source + i * 4;
        assert(memory->log[first + i].write == write);
        assert(memory->log[first + i].address == address);
        assert(memory->log[first + i].value == block_value(source + (i & 3) * 4));
    }
}

static void test_block_addresses(void)
{
    /* DM fixed, up and down, each with SM fixed, up and down. */
    static const uint32_t next[] = {0x8020, 0x8030, 0x8010};
    for (unsigned dm = 0; dm < 3; ++dm)
        for (unsigned sm = 0; sm < 3; ++sm) {
            BlockMemory memory = {.stall_at = NO_STALL, .fault_at = NO_STALL};
            Sh7604Dmac dma = start_block(0x4010, 0x8020, 8, dm << 14 | sm << 12 | 0x200);
            const unsigned step = dm ? 4 : 0;
            assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_OK);
            check_unit(&memory, 0, 0x4010, 0x8020, step, 4);
            check_registers(&dma, 0x4020, next[dm], 4);
            assert(sh7604_dmac_next(&dma, 0) == 0);
            assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_OK);
            check_unit(&memory, 8, 0x4020, next[dm], step, 4);
            assert(sh7604_dmac_next(&dma, 0) == SH7604_DMAC_NONE);
        }
}

static void test_block_waits(void)
{
    /* A wait at each of the eight accesses, asked twice. */
    for (unsigned stall = 0; stall < 8; ++stall) {
        BlockMemory memory = {.stall_at = stall, .fault_at = NO_STALL};
        Sh7604Dmac dma = start_block(0x4010, 0x8020, 8, 0x5000);
        for (unsigned i = 0; i < 2; ++i) {
            assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_WAIT);
            assert(memory.accesses == stall);
            check_registers(&dma, 0x4010, 0x8020, 8);
        }
        /* Once begun, the unit needs no new request. */
        assert(sh7604_dmac_next(&dma, 0) == (stall ? 0u : SH7604_DMAC_NONE));
        memory.stall_at = NO_STALL;
        assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_OK);
        check_unit(&memory, 0, 0x4010, 0x8020, 4, 4);
        check_registers(&dma, 0x4020, 0x8030, 4);
        assert(sh7604_dmac_next(&dma, 0) == SH7604_DMAC_NONE);
    }
}

static void test_block_end(void)
{
    /* The end sets TE and keeps IE, from which the board raises DEI. */
    for (uint32_t count = 1; count <= 5; ++count) {
        BlockMemory memory = {.stall_at = NO_STALL, .fault_at = NO_STALL};
        Sh7604Dmac dma = start_block(0x4010, 0x8020, count, 0x5204);
        uint32_t value;
        assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_OK);
        check_unit(&memory, 0, 0x4010, 0x8020, 4, count < 4 ? count : 4);
        if (count == 5) {
            assert(sh7604_dmac_read(&dma, UINT32_C(0xffffff8c), 4, &value) && value == 0x5e05);
            assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_OK);
            check_unit(&memory, 8, 0x4020, 0x8030, 4, 1);
        }
        assert(sh7604_dmac_read(&dma, UINT32_C(0xffffff88), 4, &value) && value == 0);
        assert(sh7604_dmac_read(&dma, UINT32_C(0xffffff8c), 4, &value) && value == 0x5e07);
        assert(sh7604_dmac_next(&dma, 1) == SH7604_DMAC_NONE);
    }

    /* Zero stands for 16,777,216, not for an empty last unit. */
    BlockMemory memory = {.stall_at = NO_STALL, .fault_at = NO_STALL};
    Sh7604Dmac dma = start_block(0x4010, 0x8020, 0, 0x5200);
    assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_OK);
    check_unit(&memory, 0, 0x4010, 0x8020, 4, 4);
    check_registers(&dma, 0x4020, 0x8030, UINT32_C(0xfffffc));
    assert(sh7604_dmac_next(&dma, 0) == 0);
}

static void test_block_stops(void)
{
    uint32_t value;
    /* Clearing DME or DE drops a unit under way. */
    for (unsigned i = 0; i < 2; ++i) {
        BlockMemory memory = {.stall_at = 6, .fault_at = NO_STALL};
        Sh7604Dmac dma = start_block(0x4010, 0x8020, 4, 0x5000);
        const uint32_t address = i ? UINT32_C(0xffffff8c) : UINT32_C(0xffffffb0);
        const uint32_t off = i ? 0x5c00 : 0;
        assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_WAIT);
        assert(sh7604_dmac_write(&dma, address, 4, off));
        assert(sh7604_dmac_write(&dma, address, 4, off | 1));
        assert(sh7604_dmac_next(&dma, 0) == SH7604_DMAC_NONE);
        assert(sh7604_dmac_next(&dma, 1) == 0);
        memory.stall_at = NO_STALL;
        assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_OK);
        check_unit(&memory, 6, 0x4010, 0x8020, 4, 4);
    }

    /* A fault of the bus, in the reads and in the writes. */
    for (unsigned fault = 2; fault < 8; fault += 4) {
        BlockMemory memory = {.stall_at = NO_STALL, .fault_at = fault};
        Sh7604Dmac dma = start_block(0x4010, 0x8020, 4, 0x5200);
        assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_FAULT);
        assert(memory.accesses == fault);
        assert(sh7604_dmac_read(&dma, UINT32_C(0xffffffb0), 4, &value) && value == 5);
        assert(sh7604_dmac_read(&dma, UINT32_C(0xffffff8c), 4, &value) && value == 0x5e01);
        assert(sh7604_dmac_next(&dma, 1) == SH7604_DMAC_NONE);
    }

    /* A destination on a longword boundary is enough; off it, or in single
     * address mode, nothing is accessed. */
    BlockMemory memory = {.stall_at = NO_STALL, .fault_at = NO_STALL};
    Sh7604Dmac dma = start_block(0x4010, 0x8024, 4, 0x5200);
    assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_OK);
    check_unit(&memory, 0, 0x4010, 0x8024, 4, 4);
    dma = start_block(0x4010, 0x8022, 4, 0x5200);
    assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_FAULT);
    dma = start_block(0x4012, 0x8020, 4, 0x5200);
    assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_FAULT);
    dma = start_block(0x4010, 0x8020, 4, 0x5208);
    assert(sh7604_dmac_step(&dma, 0, &block_bus, &memory) == SH2_BUS_FAULT);
    assert(memory.accesses == 8);
}

/* Byte, word and longword units: one read, one write, count down by one. */
static Sh2BusResult read_single(void *opaque, uint32_t address, unsigned size, uint32_t *value)
{
    unsigned *accesses = opaque;
    assert(address == 0x4010 && (*accesses)++ == 0);
    *value = size;
    return SH2_BUS_OK;
}

static Sh2BusResult write_single(void *opaque, uint32_t address, unsigned size, uint32_t value)
{
    unsigned *accesses = opaque;
    assert(address == 0x8020 && value == size && (*accesses)++ == 1);
    return SH2_BUS_OK;
}

static void test_single_sizes(void)
{
    const Sh2Bus bus = {.read = read_single, .write = write_single};
    for (unsigned bits = 0; bits < 3; ++bits)
        for (unsigned dm = 0; dm < 3; ++dm)
            for (unsigned sm = 0; sm < 3; ++sm) {
                const uint32_t size = 1u << bits;
                unsigned accesses = 0;
                Sh7604Dmac dma = start_block(0x4010, 0x8020, 2, 0);
                assert(sh7604_dmac_write(&dma, UINT32_C(0xffffff8c), 4,
                                         dm << 14 | sm << 12 | bits << 10 | 0x201));
                assert(sh7604_dmac_step(&dma, 0, &bus, &accesses) == SH2_BUS_OK);
                assert(accesses == 2);
                check_registers(&dma, sm == 0 ? 0x4010 : sm == 1 ? 0x4010 + size : 0x4010 - size,
                                dm == 0 ? 0x8020 : dm == 1 ? 0x8020 + size : 0x8020 - size, 1);
            }
}

int main(void)
{
    const uint32_t sar0 = UINT32_C(0xffffff80), dar0 = sar0 + 4, tcr0 = sar0 + 8;
    const uint32_t chcr0 = sar0 + 12, dmaor = UINT32_C(0xffffffb0);
    Sh7604Dmac dma = {0};
    TestMemory memory = {.stall = true};
    Sh2Bus bus = {.read = read_word, .write = write_word};
    uint32_t value;

    assert(!sh7604_dmac_write(&dma, sar0, 2, 0x4012));
    assert(sh7604_dmac_write(&dma, sar0, 4, 0x4012));
    assert(sh7604_dmac_write(&dma, dar0, 4, 0x8000));
    assert(sh7604_dmac_write(&dma, tcr0, 4, UINT32_C(0xff000002)));
    assert(sh7604_dmac_write(&dma, chcr0, 4, 0x44e1));
    assert(sh7604_dmac_next(&dma, 1) == SH7604_DMAC_NONE);
    assert(sh7604_dmac_write(&dma, dmaor, 4, 1));
    assert(sh7604_dmac_next(&dma, 0) == SH7604_DMAC_NONE);
    assert(sh7604_dmac_next(&dma, 1) == 0);
    assert(sh7604_dmac_step(&dma, 0, &bus, &memory) == SH2_BUS_WAIT);
    assert(memory.reads == 1 && memory.writes == 0);
    assert(sh7604_dmac_read(&dma, tcr0, 4, &value) && value == 2);
    assert(sh7604_dmac_next(&dma, 0) == 0);
    memory.stall = false;
    assert(sh7604_dmac_step(&dma, 0, &bus, &memory) == SH2_BUS_OK);
    assert(memory.reads == 1 && memory.writes == 1);
    assert(sh7604_dmac_next(&dma, 0) == SH7604_DMAC_NONE);
    assert(sh7604_dmac_step(&dma, 0, &bus, &memory) == SH2_BUS_OK);
    assert(memory.words[0] == 0x1234 && memory.words[1] == 0x1235);
    assert(sh7604_dmac_read(&dma, dar0, 4, &value) && value == 0x8004);
    assert(sh7604_dmac_read(&dma, sar0, 4, &value) && value == 0x4012);
    assert(sh7604_dmac_read(&dma, tcr0, 4, &value) && value == 0);
    assert(sh7604_dmac_next(&dma, 1) == SH7604_DMAC_NONE);
    assert(sh7604_dmac_write(&dma, chcr0, 4, 0x44e1)); /* TE still set. */
    assert(sh7604_dmac_read(&dma, chcr0, 4, &value) && value == 0x44e3);
    assert(sh7604_dmac_write(&dma, chcr0, 4, 0x44e1));
    assert(sh7604_dmac_next(&dma, 1) == 0);

    assert(sh7604_dmac_write(&dma, sar0, 4, 0x4013));
    assert(sh7604_dmac_step(&dma, 0, &bus, &memory) == SH2_BUS_FAULT);
    assert(sh7604_dmac_next(&dma, 1) == SH7604_DMAC_NONE);
    assert(sh7604_dmac_write(&dma, dmaor, 4, 1));
    assert(sh7604_dmac_read(&dma, dmaor, 4, &value) && value == 5);
    assert(sh7604_dmac_write(&dma, dmaor, 4, 1));
    assert(sh7604_dmac_read(&dma, dmaor, 4, &value) && value == 1);
    assert(sh7604_dmac_write(&dma, dmaor + 8, 4, 0));
    assert(sh7604_dmac_read(&dma, dmaor, 4, &value) && value == 1);

    test_single_sizes();
    test_block_addresses();
    test_block_waits();
    test_block_end();
    test_block_stops();
    return 0;
}
