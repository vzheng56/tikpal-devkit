// Host tests for yk_catalog.c's reads and writes on a partition in memory (stub_catalog/): the icons and the
// comparison with what is on flash read 4 KB at a time (B-038, 固件总策划 12-02: the flash driver lends an internal
// buffer as big as each read into PSRAM, up to 16 KB), and checked as whole as before: a piece read wrong, or flash
// broken anywhere in the icon, is ESP_ERR_INVALID_CRC; a piece that fails to read is that read's error.
// Run: bash test/run.sh
#include <stdio.h>
#include <string.h>

#include "esp_partition.h"
#include "yk_catalog.h"

static int failures, checks;
#define CHECK(cond)                                                        \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
        }                                                                  \
    } while (0)

// The fake flash: userfs's first YK_CATALOG_REGION bytes, and what was asked of it.
static uint8_t g_flash[YK_CATALOG_REGION];
static const esp_partition_t g_part = {.size = YK_CATALOG_REGION};
static int g_reads, g_read_max, g_erases;
static int g_corrupt_call = -1, g_fail_call = -1;  // that read (0: the first since reset()) comes wrong, or fails
static int g_asks, g_no_mem = -1;                  // blocks of PSRAM asked for; that one is not to be had
static size_t g_ask_max;

static void reset(void) {
    g_reads = g_read_max = g_erases = 0;
    g_corrupt_call = g_fail_call = -1;
    g_asks = 0, g_no_mem = -1, g_ask_max = 0;
}

int heap_ask(size_t size) {
    if (size > g_ask_max) g_ask_max = size;
    return g_asks++ != g_no_mem;
}

const esp_partition_t *esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t subtype,
                                                const char *label) {
    (void)type, (void)subtype;
    return !strcmp(label, "userfs") ? &g_part : NULL;
}

esp_err_t esp_partition_read(const esp_partition_t *p, size_t at, void *dst, size_t size) {
    if (p != &g_part || at + size > sizeof(g_flash)) return ESP_ERR_INVALID_ARG;
    const int call = g_reads++;
    if ((int)size > g_read_max) g_read_max = (int)size;
    if (call == g_fail_call) return ESP_FAIL;
    memcpy(dst, g_flash + at, size);
    if (call == g_corrupt_call && size) ((uint8_t *)dst)[size / 2] ^= 0x01;
    return ESP_OK;
}

esp_err_t esp_partition_write(const esp_partition_t *p, size_t at, const void *src, size_t size) {
    if (p != &g_part || at + size > sizeof(g_flash)) return ESP_ERR_INVALID_ARG;
    memcpy(g_flash + at, src, size);
    return ESP_OK;
}

esp_err_t esp_partition_erase_range(const esp_partition_t *p, size_t at, size_t size) {
    if (p != &g_part || at + size > sizeof(g_flash)) return ESP_ERR_INVALID_ARG;
    memset(g_flash + at, 0xff, size);
    g_erases++;
    return ESP_OK;
}

static void test_pieces(void) {
    yk_catalog_t cat = {.count = 3, .lang = "zh", .seq = 1};
    static const char *const slugs[] = {"breathe", "party-play", "translator"};
    for (int i = 0; i < 3; i++) {
        snprintf(cat.app[i].slug, sizeof(cat.app[i].slug), "%s", slugs[i]);
        snprintf(cat.app[i].name, sizeof(cat.app[i].name), "应用 %d", i);
        snprintf(cat.app[i].version, sizeof(cat.app[i].version), "1.0.%d", i);
        cat.app[i].icon_sha[0] = (uint8_t)(i + 1);
    }
    cat.app[0].icon_format = YK_ICON_A8;
    cat.app[0].icon_color = 0x9FB38C;
    cat.app[1].icon_format = YK_ICON_ARGB8888;
    cat.app[2].icon_format = YK_ICON_NONE;
    static uint8_t a8[4096], argb[16384], buf[16384];
    for (size_t i = 0; i < sizeof(a8); i++) a8[i] = (uint8_t)(i * 3);
    for (size_t i = 0; i < sizeof(argb); i++) argb[i] = (uint8_t)(i * 7 + 1);
    const uint8_t *icons[YK_CATALOG_MAX] = {a8, argb, NULL};
    memset(g_flash, 0xff, sizeof(g_flash));
    reset();
    CHECK(yk_catalog_write(&cat, icons) == ESP_OK && g_erases == 1);

    yk_catalog_t back;
    reset();
    CHECK(yk_catalog_read(&back) == ESP_OK && back.count == 3);
    CHECK(g_read_max <= 1024);  // the header (64 bytes) and the table (3 entries of 128)
    const yk_catalog_entry_t *in_colour = &back.app[1], *a8_one = &back.app[0];
    CHECK(in_colour->icon_format == YK_ICON_ARGB8888 && a8_one->icon_format == YK_ICON_A8);

    // An ARGB8888 icon: four reads of 4 KB, not one of 16 KB; whole and checked as before
    reset();
    CHECK(yk_catalog_icon(in_colour, buf, sizeof(buf)) == ESP_OK && !memcmp(buf, argb, sizeof(argb)));
    CHECK(g_reads == 4 && g_read_max == 4096);
    // An A8 one: one read of 4 KB, as it always was
    reset();
    CHECK(yk_catalog_icon(a8_one, buf, sizeof(a8)) == ESP_OK && !memcmp(buf, a8, sizeof(a8)));
    CHECK(g_reads == 1 && g_read_max == 4096);
    CHECK(yk_catalog_icon(&back.app[2], buf, sizeof(buf)) == ESP_ERR_NOT_FOUND);  // none
    CHECK(yk_catalog_icon(in_colour, buf, 4096) == ESP_ERR_INVALID_ARG);          // too small a buffer

    // A piece read wrong, the first, a middle one or the last: the CRC over the whole says so
    for (int k = 0; k < 4; k++) {
        reset();
        g_corrupt_call = k;
        CHECK(yk_catalog_icon(in_colour, buf, sizeof(buf)) == ESP_ERR_INVALID_CRC);
    }
    // Flash itself broken in the middle (a bit flipped in the third piece): the same
    g_flash[in_colour->icon_offset + 8192 + 5] ^= 0x10;
    reset();
    CHECK(yk_catalog_icon(in_colour, buf, sizeof(buf)) == ESP_ERR_INVALID_CRC);
    g_flash[in_colour->icon_offset + 8192 + 5] ^= 0x10;
    reset();
    CHECK(yk_catalog_icon(in_colour, buf, sizeof(buf)) == ESP_OK);
    // A piece that fails to read: its error, and no read after it
    reset();
    g_fail_call = 1;
    CHECK(yk_catalog_icon(in_colour, buf, sizeof(buf)) == ESP_FAIL && g_reads == 2);

    // The same catalog again: compared with what is on flash 4 KB at a time, nothing erased or written
    reset();
    CHECK(yk_catalog_write(&cat, icons) == ESP_OK && !g_erases && g_read_max <= 4096 && g_reads > 4);
    // Eight in colour (YK_CATALOG_MAX): written, and every read of them and of the comparison 4 KB at most
    yk_catalog_t all = {.count = YK_CATALOG_MAX, .lang = "zh"};
    const uint8_t *argbs[YK_CATALOG_MAX];
    for (int i = 0; i < YK_CATALOG_MAX; i++) {
        snprintf(all.app[i].slug, sizeof(all.app[i].slug), "app-%d", i);
        all.app[i].icon_format = YK_ICON_ARGB8888;
        all.app[i].icon_sha[0] = (uint8_t)(i + 1);
        argbs[i] = argb;
    }
    reset();
    CHECK(yk_catalog_write(&all, argbs) == ESP_OK && g_erases == 1);
    reset();
    CHECK(yk_catalog_write(&all, argbs) == ESP_OK && !g_erases && g_read_max <= 4096);  // unchanged
    CHECK(yk_catalog_read(&back) == ESP_OK && back.count == YK_CATALOG_MAX);
    reset();
    for (int i = 0; i < YK_CATALOG_MAX; i++)
        CHECK(yk_catalog_icon(&back.app[i], buf, sizeof(buf)) == ESP_OK && !memcmp(buf, argb, sizeof(argb)));
    CHECK(g_reads == 4 * YK_CATALOG_MAX && g_read_max == 4096);
}

/** 0.3.10: one block, as big as the catalog is, and 4 KB for what is on flash. No memory for any of them is neither
 *  「unchanged」 nor written: flash as it was, and the caller asks again. One byte of it other, wherever: written. */
static void test_memory(void) {
    static uint8_t argb[16384];
    for (size_t i = 0; i < sizeof(argb); i++) argb[i] = (uint8_t)(i * 11 + 3);
    yk_catalog_t cat = {.count = YK_CATALOG_MAX, .lang = "zh"};
    const uint8_t *icons[YK_CATALOG_MAX];
    for (int i = 0; i < YK_CATALOG_MAX; i++) {
        snprintf(cat.app[i].slug, sizeof(cat.app[i].slug), "app-%d", i);
        cat.app[i].icon_format = YK_ICON_ARGB8888;
        icons[i] = argb;
    }
    CHECK(yk_catalog_bytes(&cat) == 4096 + YK_CATALOG_MAX * (128 + 16384));
    const yk_catalog_t none = {.lang = "zh"};
    yk_catalog_t bad = {.count = YK_CATALOG_MAX + 1};
    CHECK(yk_catalog_bytes(&none) == 4096 && !yk_catalog_bytes(&bad) && !yk_catalog_bytes(NULL));
    memset(g_flash, 0xff, sizeof(g_flash));
    reset();
    CHECK(yk_catalog_write(&cat, icons) == ESP_OK && g_erases == 1 && g_ask_max == yk_catalog_bytes(&cat));
    const int asks = g_asks;
    CHECK(asks == 3);
    static uint8_t was[sizeof(g_flash)];
    memcpy(was, g_flash, sizeof(was));
    for (int same = 0; same < 2; same++) {
        snprintf(cat.app[0].version, sizeof(cat.app[0].version), same ? "" : "1.0.1");
        for (int i = 0; i < asks; i++) {
            reset();
            g_no_mem = i;
            CHECK(yk_catalog_write(&cat, icons) == ESP_ERR_NO_MEM && !g_erases && !memcmp(was, g_flash, sizeof(was)));
        }
    }
    // unchanged; its last byte other, its first; a piece that does not read: written, all of it
    reset();
    CHECK(yk_catalog_write(&cat, icons) == ESP_OK && !g_erases);
    for (int k = 0; k < 3; k++) {
        reset();
        if (k < 2) g_flash[k ? 4096 : yk_catalog_bytes(&cat) - 1] ^= 1;
        else g_fail_call = 20;
        CHECK(yk_catalog_write(&cat, icons) == ESP_OK && g_erases == 1);
        CHECK(!memcmp(g_flash + 4096, was + 4096, sizeof(was) - 4096));
        reset();
        CHECK(yk_catalog_write(&cat, icons) == ESP_OK && !g_erases);
    }
}

int main(void) {
    test_pieces();
    test_memory();
    printf("yk_catalog io host tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
