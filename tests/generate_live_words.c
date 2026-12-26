#include "live_words_code.h"

#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
#define VALUES(...) (const uint16_t[]){__VA_ARGS__}, sizeof((const uint16_t[]){__VA_ARGS__}) / 2

enum { WORDS = sizeof(live_code) / sizeof(*live_code), TEXT = 1 << 20 };
static uint8_t bytes[2 * WORDS], observed[(WORDS + 7) / 8];
static char text[2][TEXT], errors[1 << 14];

static const uint32_t entries[] = {FALL, ENTRY_SITE, TEST, SLOT, JUMP, CALL, WAIT, PLAIN_WAIT, PATCH, HOP};

static Sh2FunctionImage image_with(const Sh2LiveWord *live, size_t count)
{
    for (size_t i = 0; i < WORDS; ++i) {
        bytes[2 * i] = (uint8_t)(live_code[i] >> 8);
        bytes[2 * i + 1] = (uint8_t)live_code[i];
        observed[i / 8] |= (uint8_t)(1u << (i % 8));
    }
    return (Sh2FunctionImage){.base = CODE, .bytes = bytes, .size = sizeof(bytes), .entries = entries,
                              .entry_count = sizeof(entries) / sizeof(*entries), .alias_mask = MIRROR, .observed = observed, .follow_static = true,
                              .live = live, .live_count = count};
}

static bool read_back(FILE *file, char *out, size_t size)
{
    rewind(file);
    const size_t used = fread(out, 1, size - 1, file);
    out[used] = 0;
    return !fclose(file) && used < size - 1;
}

static bool emit(const Sh2FunctionImage *image, char *out)
{
    FILE *file = fopen("live_words_emitted.txt", "w+b"), *log = fopen("live_words_errors.txt", "w+b");
    if (!file || !log)
        abort();
    const bool ok = sh2_emit_functions(file, log, "live_words", image);
    if (!read_back(file, out, TEXT) || !read_back(log, errors, sizeof(errors)))
        abort();
    return ok;
}

static bool rejected(Sh2LiveWord live, const char *reason)
{
    const Sh2FunctionImage image = image_with(&live, 1);
    if (!emit(&image, text[0]) && !*text[0] && strstr(errors, reason))
        return true;
    fprintf(stderr, "%08x: %s", (unsigned)live.pc, errors);
    return false;
}

static const char *line(const char *source, const char *start, char *out, size_t size)
{
    const char *at = strstr(source, start);
    size_t length = at ? strcspn(at, "\n") : 0;
    if (length >= size)
        length = size - 1;
    memcpy(out, at ? at : "", length);
    out[length] = 0;
    return out;
}

static int rules(const Sh2LiveWord *sites, size_t count)
{
    // A declaration that cannot be compiled never becomes code.
    CHECK(rejected((Sh2LiveWord){FALL_SITE + 1, 0xffff, VALUES(NOP, RTS)}, "outside the image"));
    CHECK(rejected((Sh2LiveWord){CODE + 2 * WORDS, 0xffff, VALUES(NOP, RTS)}, "outside the image"));
    CHECK(rejected((Sh2LiveWord){FALL_SITE, 0x0ff0, VALUES(NOP, RTS)}, "neither the word nor one of its bytes"));
    CHECK(rejected((Sh2LiveWord){FALL_SITE, 0xffff, VALUES(RTS)}, "own word is not among the values"));
    CHECK(rejected((Sh2LiveWord){FALL_SITE, 0xffff, VALUES(NOP, RTS, RTS)}, "declared twice"));
    CHECK(rejected((Sh2LiveWord){TEST_SITE, 0xff00, VALUES(0x8b02, 0x8903)}, "outside the mask"));
    CHECK(rejected((Sh2LiveWord){FALL_SITE, 0xffff, VALUES(NOP, 0xffff)}, "no native instruction at 06000002"));
    CHECK(rejected((Sh2LiveWord){SLOT_SITE, 0xffff, VALUES(0x7001, RTS)}, "may not run in a delay slot"));
    // JMP needs an operation in its slot, and the word behind this site is RTS.
    CHECK(rejected((Sh2LiveWord){CODE + 0x1a, 0xffff, VALUES(0xe110, 0xaffe)}, "no native instruction at 0600001c"));
    const Sh2LiveWord twice[] = {sites[0], sites[0]};
    Sh2FunctionImage image = image_with(twice, 2);
    CHECK(!emit(&image, text[0]) && strstr(errors, "declared twice"));

    // An address that is no instruction needs nothing, and is said to need nothing.
    const Sh2LiveWord data = {CODE + 0x68, 0xffff, VALUES(0x0600, 0x0601)};
    image = image_with(&data, 1);
    CHECK(emit(&image, text[0]) && strstr(errors, "06000068 is outside the compiled code"));
    CHECK(!strstr(text[0], ".live"));

    // Without declarations nothing in the output knows of them, and the plain loop is recognized.
    image = image_with(NULL, 0);
    CHECK(emit(&image, text[0]) && !strstr(text[0], ".live") && !strstr(text[0], "SH2_LIVE_WORD(0x"));

    // The copy loop a consumer may replace as a whole is one only while its own words cannot change.
    static const uint8_t copy[] = {0x61, 0x43, 0x60, 0x53, 0x62, 0x63, 0x63, 0x04, 0x21, 0x30, 0x42, 0x10, 0x8f, 0xfb, 0x71, 0x01,
                                   0x00, 0x0b, 0x00, 0x09};
    static const uint32_t copy_entry = CODE;
    const Sh2LiveWord step = {CODE + 14, 0xffff, VALUES(0x7101, 0x7102)};
    for (unsigned changes = 0; changes < 2; ++changes) {
        image = (Sh2FunctionImage){.base = CODE, .bytes = copy, .size = sizeof(copy), .entries = &copy_entry, .entry_count = 1,
                                   .live = &step, .live_count = changes};
        CHECK(emit(&image, text[0]) && !strstr(text[0], "SH2_BIND_LINEAR_COPY(0x") == changes);
    }

    // The image may hold any of the values when it is compiled. Its code is the same module.
    char hash[2][120];
    image = image_with(sites, count);
    CHECK(emit(&image, text[0]) && emit(&image, text[1]) && !strcmp(text[0], text[1]));
    bytes[FALL_SITE - CODE + 1] = RTS;
    bytes[TEST_SITE - CODE] = 0x89;
    CHECK(emit(&image, text[1]));
    const char *code_hash = ".code_hash";
    CHECK(!strcmp(line(text[0], code_hash, hash[0], sizeof(hash[0])), line(text[1], code_hash, hash[1], sizeof(hash[1]))) && *hash[0]);
    const char *body[2] = {strstr(text[0], "\n{\n"), strstr(text[1], "\n{\n")};
    CHECK(body[0] && body[1] && !strcmp(body[0], body[1]));
    // The other byte of a byte site is ordinary code.
    image = image_with(sites, count);
    bytes[TEST_SITE - CODE + 1] = 3;
    CHECK(!emit(&image, text[1]) && strstr(errors, "outside the mask"));
    return 0;
}

int main(int argc, char **argv)
{
    static const uint16_t skip[] = {NOP, RTS}, test[] = {0x8b02, 0x8902}, slot[] = {0x7001, 0x7002, 0x4021},
                          called[] = {0xbfec, NOP}, wait[] = {0x89fc, 0x8bfc}, hop[] = {0x412b, NOP};
    static const Sh2LiveWord sites[] = {
        {FALL_SITE, 0xffff, skip, 2}, {ENTRY_SITE, 0xffff, skip, 2}, {TEST_SITE, 0xff00, test, 2}, {SLOT_SITE, 0xffff, slot, 3},
        {CALL_SITE, 0xffff, called, 2}, {WAIT_SITE, 0xff00, wait, 2}, {PATCH_SITE, 0xffff, skip, 2}, {HOP_SITE, 0xffff, hop, 2}
    };
    const size_t count = sizeof(sites) / sizeof(*sites);
    if (argc == 1)
        return rules(sites, count);
    FILE *out = fopen(argv[1], "w");
    if (!out)
        return 2;
    const Sh2FunctionImage image = image_with(sites, count);
    const bool ok = sh2_emit_functions(out, stderr, "live_words", &image);
    return !fclose(out) && ok ? 0 : 3;
}
