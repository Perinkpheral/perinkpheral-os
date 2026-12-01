/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The glyph pack partition (firmware/main/glyphs.c) on a flash in memory that behaves as
 * NOR flash: an erase sets a sector to 0xFF, a write only clears bits, and a write can be
 * made to fail as a power loss would cut it. Packs are placed, replaced, packed together
 * and removed; a pack cut short is never a pack.
 */
#include <stdlib.h>
#include <string.h>

#include "esp_partition.h"
#include "tinytest.h"

#include "../../main/glyphs.c"

#define SECTORS 16

/* The header of a pack as gfx.c reads it (pack_header_t there). */
typedef struct {
    uint32_t magic;
    uint16_t version;
    uint8_t  face_count;
    uint8_t  reserved;
    uint32_t bytes;
    char     name[GFX_PACK_NAME_MAX + 1];
} pack_header_t;
#define PACK_MAGIC   0x594C4750u /* "PGLY" */
#define PACK_VERSION 1

static union {
    uint32_t aligned;
    uint8_t  bytes[SECTORS * GLYPHS_SECTOR_BYTES];
} s_flash;
static const esp_partition_t s_glyphs = { .size = sizeof s_flash.bytes };
static int                   s_writes_left = -1; /* < 0: no power loss */

const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *label)
{
    CHECK(type == ESP_PARTITION_TYPE_DATA && subtype == PARTITION_SUBTYPE &&
          strcmp(label, PARTITION_LABEL) == 0);
    return &s_glyphs;
}

esp_err_t esp_partition_mmap(const esp_partition_t *partition, size_t offset, size_t size, int memory,
                             const void **mapped, esp_partition_mmap_handle_t *handle)
{
    (void)memory;
    CHECK(partition == &s_glyphs && offset == 0 && size == sizeof s_flash.bytes);
    *mapped = s_flash.bytes;
    *handle = 1;
    return ESP_OK;
}

esp_err_t esp_partition_erase_range(const esp_partition_t *partition, size_t offset, size_t size)
{
    CHECK(partition == &s_glyphs && offset % GLYPHS_SECTOR_BYTES == 0 && size % GLYPHS_SECTOR_BYTES == 0);
    CHECK(offset + size <= sizeof s_flash.bytes);
    memset(s_flash.bytes + offset, 0xFF, size);
    return ESP_OK;
}

esp_err_t esp_partition_write(const esp_partition_t *partition, size_t offset, const void *bytes, size_t size)
{
    CHECK(partition == &s_glyphs && offset + size <= sizeof s_flash.bytes);
    if (s_writes_left == 0) {
        return ESP_FAIL; /* the power went before this write */
    }
    if (s_writes_left > 0) {
        s_writes_left--;
    }
    const uint8_t *source = bytes;
    for (size_t i = 0; i < size; i++) {
        s_flash.bytes[offset + i] &= source[i]; /* NOR: only ones become zeros */
    }
    return ESP_OK;
}

/* A pack of `size` bytes with no faces: valid, named, filled with `fill`. */
static uint8_t *pack(const char *name, size_t size, uint8_t fill)
{
    uint32_t *words = malloc((size + 3) & ~(size_t)3);
    uint8_t  *bytes = (uint8_t *)words;
    memset(bytes, fill, size);
    pack_header_t header = { .magic = PACK_MAGIC, .version = PACK_VERSION, .bytes = (uint32_t)size };
    strncpy(header.name, name, sizeof header.name - 1);
    memcpy(bytes, &header, sizeof header);
    return bytes;
}

/* The flash holds `name` with exactly these bytes. */
static bool holds(const char *name, const uint8_t *expected, size_t size)
{
    int sector = sector_of(name);
    return sector >= 0 && pack_at(sector) == size &&
           memcmp(s_flash.bytes + (size_t)sector * GLYPHS_SECTOR_BYTES, expected, size) == 0;
}

static void blank(void)
{
    memset(s_flash.bytes, 0xFF, sizeof s_flash.bytes);
    s_writes_left = -1;
    glyphs_start();
}

static void test_an_empty_partition(void)
{
    blank();
    glyphs_pack_t packs[GLYPHS_PACKS_MAX];
    CHECK(glyphs_list(packs) == 0);
    CHECK(glyphs_free_bytes() == sizeof s_flash.bytes);
    CHECK(!glyphs_remove("latin"));
}

static void test_install_list_remove(void)
{
    blank();
    uint8_t *latin = pack("latin", 5000, 0x11), *greek = pack("greek", 9000, 0x22);
    CHECK(glyphs_install(latin, 5000));
    CHECK(glyphs_install(greek, 9000));
    glyphs_pack_t packs[GLYPHS_PACKS_MAX];
    CHECK(glyphs_list(packs) == 2);
    CHECK_STR(packs[0].name, "latin");
    CHECK(packs[0].bytes == 5000 && packs[1].bytes == 9000);
    CHECK(glyphs_free_bytes() == (SECTORS - 2 - 3) * GLYPHS_SECTOR_BYTES);
    CHECK(holds("latin", latin, 5000) && holds("greek", greek, 9000));
    /* What the partition holds after a restart is what it held. */
    glyphs_start();
    CHECK(glyphs_list(packs) == 2 && holds("greek", greek, 9000));
    CHECK(glyphs_remove("latin"));
    CHECK(glyphs_list(packs) == 1 && sector_of("latin") < 0 && holds("greek", greek, 9000));
    CHECK(glyphs_free_bytes() == (SECTORS - 3) * GLYPHS_SECTOR_BYTES);
    free(latin);
    free(greek);
}

static void test_refused_packs_change_nothing(void)
{
    blank();
    uint8_t *latin = pack("latin", 5000, 0x11);
    CHECK(glyphs_install(latin, 5000));
    uint8_t *big = pack("big", GLYPHS_PACK_MAX_BYTES + 4, 0x33);
    CHECK(!glyphs_install(big, GLYPHS_PACK_MAX_BYTES + 4));
    uint8_t *nameless = pack("", 100, 0x44);
    CHECK(!glyphs_install(nameless, 100));
    uint8_t *cut = pack("cut", 5000, 0x55);
    CHECK(!glyphs_install(cut, 4999)); /* the pack says 5000 bytes, 4999 came */
    glyphs_pack_t packs[GLYPHS_PACKS_MAX];
    CHECK(glyphs_list(packs) == 1 && holds("latin", latin, 5000));
    free(latin);
    free(big);
    free(nameless);
    free(cut);
}

static void test_no_room_keeps_what_is_there(void)
{
    blank();
    /* 16 sectors: two packs of seven, two sectors free. */
    uint8_t *a = pack("a", 7 * GLYPHS_SECTOR_BYTES, 0x0A), *b = pack("b", 7 * GLYPHS_SECTOR_BYTES, 0x0B);
    CHECK(glyphs_install(a, 7 * GLYPHS_SECTOR_BYTES) && glyphs_install(b, 7 * GLYPHS_SECTOR_BYTES));
    uint8_t *c = pack("c", 3 * GLYPHS_SECTOR_BYTES, 0x0C);
    CHECK(!glyphs_install(c, 3 * GLYPHS_SECTOR_BYTES));
    /* A new "a" of 8 sectors: the 7 of the old one and the 2 free hold it, so the old one goes
     * first. One of 10 does not fit either way, and the old one stays. */
    uint8_t *a_big = pack("a", 8 * GLYPHS_SECTOR_BYTES, 0x1A);
    CHECK(glyphs_install(a_big, 8 * GLYPHS_SECTOR_BYTES));
    CHECK(holds("a", a_big, 8 * GLYPHS_SECTOR_BYTES) && holds("b", b, 7 * GLYPHS_SECTOR_BYTES));
    uint8_t *a_huge = pack("a", 8 * GLYPHS_SECTOR_BYTES + 1, 0x2A);
    CHECK(!glyphs_install(a_huge, 8 * GLYPHS_SECTOR_BYTES + 1));
    CHECK(holds("a", a_big, 8 * GLYPHS_SECTOR_BYTES) && holds("b", b, 7 * GLYPHS_SECTOR_BYTES));
    free(a);
    free(b);
    free(c);
    free(a_big);
    free(a_huge);
}

static void test_a_replacement_and_room_for_both(void)
{
    blank();
    uint8_t *old = pack("latin", 5000, 0x11), *new = pack("latin", 6000, 0x99);
    CHECK(glyphs_install(old, 5000));
    CHECK(glyphs_install(new, 6000));
    glyphs_pack_t packs[GLYPHS_PACKS_MAX];
    CHECK(glyphs_list(packs) == 1 && holds("latin", new, 6000));
    CHECK(glyphs_free_bytes() == (SECTORS - 2) * GLYPHS_SECTOR_BYTES);
    free(old);
    free(new);
}

static void test_fragmented_space_is_packed_together(void)
{
    blank();
    /* a(2) b(3) c(2) d(3): removing a and c leaves 2 + 2 + 6 free sectors, no run of 7. */
    uint8_t *a = pack("a", 2 * GLYPHS_SECTOR_BYTES, 1), *b = pack("b", 3 * GLYPHS_SECTOR_BYTES - 7, 2);
    uint8_t *c = pack("c", 2 * GLYPHS_SECTOR_BYTES, 3), *d = pack("d", 3 * GLYPHS_SECTOR_BYTES, 4);
    CHECK(glyphs_install(a, 2 * GLYPHS_SECTOR_BYTES) && glyphs_install(b, 3 * GLYPHS_SECTOR_BYTES - 7));
    CHECK(glyphs_install(c, 2 * GLYPHS_SECTOR_BYTES) && glyphs_install(d, 3 * GLYPHS_SECTOR_BYTES));
    CHECK(glyphs_remove("a") && glyphs_remove("c"));
    uint8_t *e = pack("e", 7 * GLYPHS_SECTOR_BYTES, 5);
    CHECK(free_run(7) < 0 && glyphs_free_bytes() == 10 * GLYPHS_SECTOR_BYTES);
    CHECK(glyphs_install(e, 7 * GLYPHS_SECTOR_BYTES));
    CHECK(holds("b", b, 3 * GLYPHS_SECTOR_BYTES - 7) && holds("d", d, 3 * GLYPHS_SECTOR_BYTES));
    CHECK(holds("e", e, 7 * GLYPHS_SECTOR_BYTES));
    CHECK(sector_of("b") == 0 && sector_of("d") == 3); /* side by side from the start */
    glyphs_pack_t packs[GLYPHS_PACKS_MAX];
    CHECK(glyphs_list(packs) == 3 && glyphs_free_bytes() == 3 * GLYPHS_SECTOR_BYTES);
    free(a);
    free(b);
    free(c);
    free(d);
    free(e);
}

static void test_a_power_loss_leaves_no_partial_pack(void)
{
    blank();
    uint8_t *latin = pack("latin", 5000, 0x11), *greek = pack("greek", 9000, 0x22);
    CHECK(glyphs_install(latin, 5000));
    /* The body is written, the power goes before the magic: no pack, nothing else lost. */
    s_writes_left = 1;
    CHECK(!glyphs_install(greek, 9000));
    s_writes_left = -1;
    glyphs_start();
    glyphs_pack_t packs[GLYPHS_PACKS_MAX];
    CHECK(glyphs_list(packs) == 1 && holds("latin", latin, 5000) && sector_of("greek") < 0);
    /* The sectors that held nothing valid are free again. */
    CHECK(glyphs_install(greek, 9000) && holds("greek", greek, 9000));
    free(latin);
    free(greek);
}

static void test_a_power_loss_while_packing_together(void)
{
    blank();
    uint8_t *a = pack("a", 2 * GLYPHS_SECTOR_BYTES, 1), *b = pack("b", 3 * GLYPHS_SECTOR_BYTES, 2);
    uint8_t *c = pack("c", 2 * GLYPHS_SECTOR_BYTES, 3), *d = pack("d", 3 * GLYPHS_SECTOR_BYTES, 4);
    CHECK(glyphs_install(a, 2 * GLYPHS_SECTOR_BYTES) && glyphs_install(b, 3 * GLYPHS_SECTOR_BYTES));
    CHECK(glyphs_install(c, 2 * GLYPHS_SECTOR_BYTES) && glyphs_install(d, 3 * GLYPHS_SECTOR_BYTES));
    CHECK(glyphs_remove("a") && glyphs_remove("c"));
    /* Moving "b" down: the power goes after its second sector. */
    s_writes_left = 1;
    uint8_t *e = pack("e", 7 * GLYPHS_SECTOR_BYTES, 5);
    CHECK(!glyphs_install(e, 7 * GLYPHS_SECTOR_BYTES));
    s_writes_left = -1;
    glyphs_start();
    /* "b" is lost, as the move promises; no partial pack, "d" is whole. */
    glyphs_pack_t packs[GLYPHS_PACKS_MAX];
    int           count = glyphs_list(packs);
    CHECK(holds("d", d, 3 * GLYPHS_SECTOR_BYTES));
    for (int i = 0; i < count; i++) {
        CHECK(strcmp(packs[i].name, "d") == 0 || holds(packs[i].name, b, 3 * GLYPHS_SECTOR_BYTES));
    }
    free(a);
    free(b);
    free(c);
    free(d);
    free(e);
}

int main(void)
{
    test_an_empty_partition();
    test_install_list_remove();
    test_refused_packs_change_nothing();
    test_no_room_keeps_what_is_there();
    test_a_replacement_and_room_for_both();
    test_fragmented_space_is_packed_together();
    test_a_power_loss_leaves_no_partial_pack();
    test_a_power_loss_while_packing_together();
    REPORT();
}
