/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "gfx.h"
#include "gfx_icon_art.h"
#include "gfx_icons.h"

#include <stdio.h>
#include <string.h>

#include "tinytest.h"

#define W 64
#define H 16

static uint8_t bits[W / 8 * H];
static gfx_t   g;

static void fresh(void)
{
    gfx_init(&g, bits, W, H);
    gfx_clear(&g, false);
}

static int count_black(void)
{
    int n = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            n += gfx_get(&g, x, y);
        }
    }
    return n;
}

static void test_clear_and_pixel(void)
{
    fresh();
    CHECK(bits[0] == 0xFF);
    CHECK(count_black() == 0);

    gfx_pixel(&g, 0, 0, true);
    CHECK(bits[0] == 0x7F); /* MSB is the left pixel */
    CHECK(gfx_get(&g, 0, 0));
    gfx_pixel(&g, 7, 1, true);
    CHECK(bits[W / 8] == 0xFE);
    gfx_pixel(&g, 0, 0, false);
    CHECK(!gfx_get(&g, 0, 0));

    /* out of range: ignored, not written */
    gfx_pixel(&g, -1, 0, true);
    gfx_pixel(&g, W, 0, true);
    gfx_pixel(&g, 0, H, true);
    CHECK(count_black() == 1);
    CHECK(!gfx_get(&g, W, 0));

    gfx_clear(&g, true);
    CHECK(count_black() == W * H);
}

static void test_line(void)
{
    fresh();
    gfx_draw_line(&g, 2, 3, 9, 3, true);
    CHECK(count_black() == 8); /* both ends are drawn */
    CHECK(gfx_get(&g, 2, 3) && gfx_get(&g, 9, 3));

    fresh();
    gfx_draw_line(&g, 5, 10, 5, 4, true); /* backwards works the same */
    CHECK(count_black() == 7 && gfx_get(&g, 5, 4) && gfx_get(&g, 5, 10));

    fresh();
    gfx_draw_line(&g, 0, 0, 7, 7, true);
    CHECK(count_black() == 8 && gfx_get(&g, 3, 3));

    fresh();
    gfx_draw_line(&g, 4, 4, 4, 4, true);
    CHECK(count_black() == 1);

    /* a line that leaves the surface is cut, not wrapped */
    fresh();
    gfx_draw_line(&g, W - 3, 0, W + 20, 0, true);
    CHECK(count_black() == 3);
}

static void test_viewport(void)
{
    fresh();
    gfx_t v;
    gfx_viewport(&g, &v, 8, 4, 16, 8);
    CHECK(v.w == 16 && v.h == 8);

    /* its 0,0 is the parent's 8,4 */
    gfx_pixel(&v, 0, 0, true);
    CHECK(gfx_get(&g, 8, 4) && gfx_get(&v, 0, 0));
    CHECK(count_black() == 1);

    /* nothing lands outside it, on any side */
    gfx_pixel(&v, -1, 0, true);
    gfx_pixel(&v, 0, -1, true);
    gfx_pixel(&v, 16, 0, true);
    gfx_pixel(&v, 0, 8, true);
    CHECK(count_black() == 1);

    /* nor is anything outside it read through it */
    gfx_pixel(&g, 7, 4, true);
    gfx_pixel(&g, 24, 4, true);
    CHECK(!gfx_get(&v, -1, 0) && !gfx_get(&v, 16, 0));
    gfx_pixel(&g, 7, 4, false);
    gfx_pixel(&g, 24, 4, false);

    /* a fill larger than the viewport is cut to it */
    gfx_fill(&v, -100, -100, 1000, 1000, true);
    CHECK(count_black() == 16 * 8);
    CHECK(gfx_get(&g, 23, 11) && !gfx_get(&g, 24, 11) && !gfx_get(&g, 23, 12));

    /* clear is the viewport's, the rest of the buffer stays */
    gfx_clear(&g, true);
    gfx_clear(&v, false);
    CHECK(count_black() == W * H - 16 * 8);

    /* a viewport in a viewport: origins add up, the outer one still clips */
    fresh();
    gfx_t inner;
    gfx_viewport(&v, &inner, 12, 4, 100, 100);
    gfx_clear(&inner, true);
    CHECK(count_black() == 4 * 4);
    CHECK(gfx_get(&g, 20, 8) && gfx_get(&g, 23, 11) && !gfx_get(&g, 19, 8));

    /* hanging over the parent's top left: only the part inside exists,
     * and the view's 0,0 is off the buffer */
    fresh();
    gfx_t corner;
    gfx_viewport(&g, &corner, -4, -2, 12, 6);
    gfx_clear(&corner, true);
    CHECK(count_black() == 8 * 4);
    CHECK(gfx_get(&g, 0, 0) && gfx_get(&g, 7, 3) && !gfx_get(&g, 8, 0) && !gfx_get(&g, 0, 4));
    CHECK(!gfx_get(&corner, 0, 0) && gfx_get(&corner, 4, 2));

    /* entirely outside the parent: draws nothing */
    fresh();
    gfx_t gone;
    gfx_viewport(&g, &gone, W + 10, 0, 8, 8);
    gfx_clear(&gone, true);
    CHECK(count_black() == 0);
}

static void test_fill_frame(void)
{
    fresh();
    gfx_fill(&g, 2, 3, 4, 5, true);
    CHECK(count_black() == 20);
    CHECK(gfx_get(&g, 2, 3) && gfx_get(&g, 5, 7));
    CHECK(!gfx_get(&g, 6, 7) && !gfx_get(&g, 5, 8));

    fresh();
    gfx_frame(&g, 0, 0, 10, 10, 2, true);
    CHECK(count_black() == 100 - 36);
    CHECK(gfx_get(&g, 1, 5) && gfx_get(&g, 8, 5));
    CHECK(!gfx_get(&g, 2, 2) && !gfx_get(&g, 5, 5));
}

static void test_text_square(void)
{
    /* scale 5: strokes 5, gaps 6, the 27 px square of the glyphs */
    CHECK(gfx_text_sq_height(5) == 27);
    CHECK(gfx_text_sq_width_ex("0", 5, 5) == 27);
    CHECK(gfx_text_sq_width_ex("l", 5, 5) == 5);  /* one stroke */
    CHECK(gfx_text_sq_width_ex("1", 5, 5) == 11); /* flag and stem: 6 + 5 */
    CHECK(gfx_text_sq_width_ex("00", 5, 5) == 27 + 5 + 27);
    CHECK(gfx_text_sq_width_ex("00", 5, 10) == 64);
    CHECK(gfx_text_sq_width_ex("a b", 5, 5) == 27 + 5 + 11 + 5 + 27); /* space is stroke + gap */

    /* '0' at scale 1 (strokes 1, gaps 1 -> 5 x 5): a ring */
    fresh();
    int w = gfx_text_sq_ex(&g, 0, 0, "0", 1, true, 1);
    CHECK(w == 5);
    CHECK(count_black() == 16);
    CHECK(gfx_get(&g, 0, 0) && gfx_get(&g, 4, 4) && !gfx_get(&g, 2, 2));

    /* 'e' as in "error": the middle bar stops at the centre stroke */
    fresh();
    gfx_text_sq_ex(&g, 0, 0, "e", 1, true, 1);
    CHECK(gfx_get(&g, 2, 2) && !gfx_get(&g, 4, 2) && gfx_get(&g, 4, 1) && !gfx_get(&g, 4, 3));

    /* 'N' has its diagonal: the centre pixel is ink, the stems too */
    fresh();
    gfx_text_sq_ex(&g, 0, 0, "N", 1, true, 1);
    CHECK(gfx_get(&g, 2, 2) && gfx_get(&g, 0, 2) && gfx_get(&g, 4, 2) && !gfx_get(&g, 2, 0));

    /* white ink on black */
    gfx_clear(&g, true);
    gfx_text_sq_ex(&g, 0, 0, "l", 1, false, 1);
    CHECK(count_black() == W * H - 5);

    /* unknown draws '?' and never reads past the string */
    fresh();
    gfx_text_sq_ex(&g, 0, 0, "\xD0\x96", 1, true, 1);
    int q = count_black();
    fresh();
    gfx_text_sq_ex(&g, 0, 0, "?", 1, true, 1);
    CHECK(q == count_black() && q > 0);
}

/* A two-glyph bitmap font by hand: 'I' is a 1x3 bar, '?' a 2x2 block,
 * as tools/perinkpheral font would emit them. */
static const uint8_t     tiny_bits[] = { 0x80, 0x80, 0x80, 0xC0, 0xC0 };
static const gfx_glyph_t tiny_glyphs[] = {
    { '?', 2, 2, 0, 2, 3, 3 },
    { 'I', 1, 3, 1, 3, 3, 0 },
};
static const gfx_font_t tiny = {
    .ascent = 3, .descent = 1, .glyphs = tiny_glyphs, .count = 2, .bits = tiny_bits, .scale = 1
};
static const gfx_font_t tiny_tripled = {
    .ascent = 3, .descent = 1, .glyphs = tiny_glyphs, .count = 2, .bits = tiny_bits, .scale = 3
};

/* The same dots, three pixels each. */
static void test_text_font_scaled(void)
{
    fresh();
    CHECK(gfx_font_height(&tiny_tripled) == 12 && gfx_font_ascent(&tiny_tripled) == 9);
    CHECK(gfx_font_cap_height(&tiny_tripled) == 6); /* no 'H': the '?' stands in */
    CHECK(gfx_text_font_width(&tiny_tripled, "II") == 18);
    /* the ink: from the first bar's bearing to the second bar's end, not the pen's advance */
    int first, end;
    gfx_text_font_ink(&tiny_tripled, "II", &first, &end);
    CHECK(first == 3 && end == 15);
    gfx_text_font_ink(&tiny_tripled, "", &first, &end);
    CHECK(first == 0 && end == 0);
    /* with the digits in columns the advance of a digit changes, the ink of a letter does not */
    gfx_text_tabular_ink(&tiny_tripled, "II", &first, &end);
    CHECK(first == 3 && end == 15);
    /* baseline at y = 12: the bar is 3 x 9 pixels at x = 3..5, y = 3..11 */
    CHECK(gfx_text_font(&g, 0, 12, &tiny_tripled, "I", true) == 9);
    int black = 0;
    for (int y = 0; y < 20; y++) {
        for (int x = 0; x < 20; x++) {
            bool inside = x >= 3 && x < 6 && y >= 3 && y < 12;
            CHECK(gfx_get(&g, x, y) == inside);
            black += gfx_get(&g, x, y);
        }
    }
    CHECK(black == 27);

    /* every size in the firmware is the same face */
    for (int id = 0; id < GFX_FONT_COUNT; id++) {
        const gfx_font_t *font = gfx_font((gfx_font_id_t)id);
        CHECK(font != NULL && gfx_text_font_width(font, "0") == 7 * font->scale);
        CHECK(gfx_font_cap_height(font) == 8 * font->scale);
    }
    CHECK(gfx_font(GFX_FONT_COUNT) == NULL && gfx_font((gfx_font_id_t)-1) == NULL);
    CHECK(gfx_font_height(gfx_font_system()) == 30);
}

static void test_text_font(void)
{
    fresh();
    CHECK(gfx_font_height(&tiny) == 4);
    CHECK(gfx_text_font_width(&tiny, "II") == 6);
    CHECK(gfx_text_font_width(&tiny, "x") == 3); /* unknown -> '?' */

    /* baseline at y = 5: the bar occupies rows 2..4 at x = 1 (left bearing 1) */
    int adv = gfx_text_font(&g, 0, 5, &tiny, "I", true);
    CHECK(adv == 3);
    CHECK(count_black() == 3);
    CHECK(gfx_get(&g, 1, 2) && gfx_get(&g, 1, 4) && !gfx_get(&g, 1, 5) && !gfx_get(&g, 0, 3));

    /* unknown code points draw the '?' block, and the pen advances */
    fresh();
    gfx_text_font(&g, 0, 5, &tiny, "\xE4\xB8\xADI", true);
    CHECK(gfx_get(&g, 0, 3) && gfx_get(&g, 1, 4) && gfx_get(&g, 4, 2));
    CHECK(count_black() == 7);
}

/* The degree sign is drawn separately from the font's bitmaps: a
 * square with a hole at the top of the capitals. */
static void test_degree_sign(void)
{
    const gfx_font_t *font = gfx_font_system();
    int               digits = gfx_text_font_width(font, "21");
    int               with_sign = gfx_text_font_width(font, "21\xC2\xB0");
    int               with_unit = gfx_text_font_width(font, "21\xC2\xB0"
                                                            "C");
    CHECK(with_sign == digits + 2 + 6); /* a gap and the sign, nothing after */
    CHECK(with_unit == with_sign + 2 + gfx_text_font_width(font, "C"));
    CHECK(gfx_text_font_width(font, "21\xC3\xA9") == digits + gfx_text_font_width(font, "?"));

    fresh();
    int baseline = H, capitals = gfx_font_cap_height(font);
    gfx_text_font(&g, 0, baseline, font, "\xC2\xB0", true);
    CHECK(gfx_get(&g, 2, baseline - capitals));          /* its corner */
    CHECK(!gfx_get(&g, 2 + 2, baseline - capitals + 2)); /* its hole */
    CHECK(gfx_get(&g, 2 + 5, baseline - capitals + 5));
    CHECK(!gfx_get(&g, 2 + 6, baseline - capitals));
    for (int family = GFX_FAMILY_DEPARTURE_MONO; family <= GFX_FAMILY_JERSEY; family++) {
        gfx_font_use((gfx_family_t)family);
        for (int size = GFX_FONT_TEXT; size <= GFX_FONT_SMALL; size++) {
            const gfx_font_t *measured = gfx_font(size);
            const char       *texts[] = { "\xC2\xB0",
                                          "\xC2\xB0"
                                          "C",
                                          "A\xC2\xB0",
                                          "A\xC2\xB0"
                                          "C" };
            for (size_t index = 0; index < sizeof texts / sizeof texts[0]; index++) {
                uint8_t pixels[400 / 8 * 300];
                gfx_t   surface;
                gfx_init(&surface, pixels, 400, 300);
                gfx_clear(&surface, false);
                gfx_text_font(&surface, 0, 200, measured, texts[index], true);
                int first, end, actual_first = 400, actual_end = 0;
                gfx_text_font_ink(measured, texts[index], &first, &end);
                for (int x = 0; x < 400; x++) {
                    for (int y = 0; y < 300; y++) {
                        if (gfx_get(&surface, x, y)) {
                            actual_first = x < actual_first ? x : actual_first;
                            actual_end = x + 1 > actual_end ? x + 1 : actual_end;
                        }
                    }
                }
                CHECK(first == actual_first && end == actual_end);
            }
        }
    }
    gfx_font_use(GFX_FAMILY_DEPARTURE_MONO);
}

/* A picture: two bytes of size, then a bit a cell; drawn a cell so many
 * pixels. */
static void test_picture(void)
{
    static const uint8_t PICTURE[] = { 3, 2, 0xA0, 0x40 }; /* "#.#" over ".#." */
    CHECK(gfx_picture_width(PICTURE) == 3 && gfx_picture_height(PICTURE) == 2);
    CHECK(gfx_picture_bytes(PICTURE) == (int)sizeof PICTURE);
    fresh();
    gfx_draw_picture(&g, 10, 4, PICTURE, 2, true);
    CHECK(count_black() == 3 * 2 * 2);
    CHECK(gfx_get(&g, 10, 4) && gfx_get(&g, 11, 5) && !gfx_get(&g, 12, 4) && gfx_get(&g, 14, 4));
    CHECK(gfx_get(&g, 12, 6) && gfx_get(&g, 13, 7) && !gfx_get(&g, 10, 6));
}

/* The picture's runs go out as rectangles; every inked pixel comes out as gfx_pixel would put
 * it, at any whole scale, past the buffer's edge included. */
static void test_picture_as_pixels(void)
{
    enum { SURFACE_W = 64, SURFACE_H = 48, PICTURE_W = 37, PICTURE_H = 23 };
    static uint8_t picture[GFX_PICTURE_HEADER + PICTURE_H * (PICTURE_W + 7) / 8];
    static uint8_t filled[SURFACE_W / 8 * SURFACE_H], drawn[SURFACE_W / 8 * SURFACE_H];
    picture[0] = PICTURE_W;
    picture[1] = PICTURE_H;
    uint8_t *bits = picture + GFX_PICTURE_HEADER;
    uint32_t state = 3;
    for (int turn = 0; turn < 3000; turn++) {
        for (size_t i = 0; i < sizeof picture - GFX_PICTURE_HEADER; i++) {
            state = state * 1103515245u + 12345u;
            bits[i] = (uint8_t)(state >> 16);
        }
        state = state * 1103515245u + 12345u;
        memset(filled, (int)(state >> 20), sizeof filled);
        memcpy(drawn, filled, sizeof drawn);
        gfx_t whole_a, whole_b;
        gfx_init(&whole_a, filled, SURFACE_W, SURFACE_H);
        gfx_init(&whole_b, drawn, SURFACE_W, SURFACE_H);
        int cell = 1 + (int)(state / 91 % 4);
        state = state * 1103515245u + 12345u;
        int  x = (int)(state % (SURFACE_W + 40)) - 20, y = (int)(state / 64 % (SURFACE_H + 30)) - 15;
        bool black = (state >> 13) & 1;
        gfx_draw_picture(&whole_a, x, y, picture, cell, black);
        for (int row = 0; row < PICTURE_H; row++) {
            for (int column = 0; column < PICTURE_W; column++) {
                if ((bits[row * gfx_row_bytes(PICTURE_W) + column / 8] & gfx_bit_of(column)) == 0) {
                    continue;
                }
                for (int dy = 0; dy < cell; dy++) {
                    for (int dx = 0; dx < cell; dx++) {
                        gfx_pixel(&whole_b, x + column * cell + dx, y + row * cell + dy, black);
                    }
                }
            }
        }
        CHECK(memcmp(filled, drawn, sizeof filled) == 0);
    }
}

/* Russian is drawn in Latin letters, and so is a careful typist's punctuation. */
static void test_in_latin(void)
{
    const gfx_font_t *font = gfx_font_system();
    CHECK(gfx_text_font_width(font, "\xD0\x96\xD1\x83\xD0\xBA") == gfx_text_font_width(font, "Zhuk"));
    CHECK(gfx_text_font_width(font, "\xD0\xBE\xD0\xB1\xD1\x8A\xD0\xB5\xD0\xBA\xD1\x82") ==
          gfx_text_font_width(font, "obekt")); /* the hard sign has no sound */
    CHECK(gfx_text_font_width(font, "a \xE2\x80\x94 b\xE2\x80\xA6") == gfx_text_font_width(font, "a - b..."));
    CHECK(gfx_text_font_width(font, "\xE4\xB8\xAD") == gfx_text_font_width(font, "?"));
    char fitted[32];
    gfx_fit_text(font, "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2\xD0\xB0", gfx_text_font_width(font, "Mo..."),
                 fitted, sizeof fitted);
    CHECK_STR(fitted, "\xD0\x9C\xD0\xBE...");
}

/* A glyph pack adds letters to a face; without it they are spelled. */
static void test_glyph_pack(void)
{
    /* One face, one glyph: U+0416 as a block 2 wide and 3 tall, advance 4. */
    static const union {
        uint32_t aligned;
        uint8_t  bytes[24 + 8 + 12 + 4];
    } PACK = { .bytes = {
                   'P',  'G',  'L',  'Y',  1,
                   0,    1,    0,    48,   0,
                   0,    0,    't',  'e',  's',
                   't',  0,    0,    0,    0,
                   0,    0,    0,    0,    GFX_FACE_DEPARTURE_11,
                   0,    1,    0,    3,    0,
                   0,    0,    0x16, 0x04, 2,
                   3,    0,    3,    4,    0,
                   0,    0,    0,    0,    0xC0,
                   0xC0, 0xC0, 0x00,
               } };
    const gfx_font_t *font = gfx_font_system(); /* Departure Mono, two pixels a dot */
    const char       *zhe = "\xD0\x96";
    gfx_packs_clear();
    CHECK(gfx_text_font_width(font, zhe) == gfx_text_font_width(font, "Zh"));

    CHECK(gfx_pack_bytes(PACK.bytes, sizeof PACK.bytes) == sizeof PACK.bytes);
    CHECK(gfx_pack_bytes(PACK.bytes, sizeof PACK.bytes - 1) == 0); /* cut short */
    CHECK(gfx_pack_add(PACK.bytes, sizeof PACK.bytes));
    CHECK_STR(gfx_pack_name(PACK.bytes), "test");
    CHECK(gfx_text_font_width(font, zhe) == 4 * font->scale);
    fresh();
    gfx_text_font(&g, 0, 8, font, zhe, true);
    CHECK(count_black() == 2 * 3 * font->scale * font->scale);
    /* another family's faces do not take it */
    gfx_font_use(GFX_FAMILY_JERSEY);
    const gfx_font_t *jersey = gfx_font_system();
    CHECK(gfx_text_font_width(jersey, zhe) == gfx_text_font_width(jersey, "Zh"));
    gfx_font_use(GFX_FAMILY_DEPARTURE_MONO);

    gfx_packs_clear();
    CHECK(gfx_text_font_width(font, zhe) == gfx_text_font_width(font, "Zh"));

    /* an invalid pack is refused: a glyph that points past the bitmaps */
    union {
        uint32_t aligned;
        uint8_t  bytes[sizeof PACK.bytes];
    } broken;
    memcpy(broken.bytes, PACK.bytes, sizeof broken.bytes);
    broken.bytes[24 + 8 + 8] = 200;
    CHECK(!gfx_pack_add(broken.bytes, sizeof broken.bytes));
    memcpy(broken.bytes, PACK.bytes, sizeof broken.bytes);
    /* An installed pack from an earlier firmware cannot replace a base currency glyph. */
    broken.bytes[32] = 0xac;
    broken.bytes[33] = 0x20;
    int euro_width = gfx_text_font_width(font, "€");
    CHECK(gfx_pack_add(broken.bytes, sizeof broken.bytes));
    CHECK(gfx_text_font_width(font, "€") == euro_width);
    gfx_packs_clear();
    memcpy(broken.bytes, PACK.bytes, sizeof broken.bytes);
    /* A pack's own currency glyph takes precedence over the generic currency sign. */
    broken.bytes[32] = 0xb9;
    broken.bytes[33] = 0x20;
    CHECK(gfx_pack_add(broken.bytes, sizeof broken.bytes));
    CHECK(gfx_text_font_width(font, "₹") == 4 * font->scale);
    fresh();
    gfx_text_font(&g, 0, 8, font, "₹", true);
    CHECK(count_black() == 2 * 3 * font->scale * font->scale);
    gfx_packs_clear();
    memcpy(broken.bytes, PACK.bytes, sizeof broken.bytes);
    broken.bytes[0] = 'X';
    CHECK(!gfx_pack_add(broken.bytes, sizeof broken.bytes));

    /* On the device, these bitmap sizes wrap to zero if padded first. */
    for (uint8_t low = 0xfd;; low++) {
        memcpy(broken.bytes, PACK.bytes, sizeof broken.bytes);
        memset(broken.bytes + 24 + 4, 0xff, sizeof(uint32_t));
        broken.bytes[24 + 4] = low;
        broken.bytes[24 + 8 + 8] = 0xff;
        broken.bytes[24 + 8 + 9] = 0xff;
        CHECK(gfx_pack_bytes(broken.bytes, sizeof broken.bytes) == 0);
        CHECK(!gfx_pack_add(broken.bytes, sizeof broken.bytes));
        if (low == 0xff) {
            break;
        }
    }
    /* A bitmap that fits without its required padding still crosses the pack boundary. */
    memcpy(broken.bytes, PACK.bytes, sizeof broken.bytes);
    broken.bytes[8]--;
    CHECK(gfx_pack_bytes(broken.bytes, sizeof broken.bytes) == 0);
}

static void check_same_text(const gfx_font_t *font, const char *text, const char *expected)
{
    uint8_t actual_bits[400 / 8 * 300], expected_bits[sizeof actual_bits];
    gfx_t   actual, reference;
    gfx_init(&actual, actual_bits, 400, 300);
    gfx_init(&reference, expected_bits, 400, 300);
    gfx_clear(&actual, false);
    gfx_clear(&reference, false);
    int width = gfx_text_font(&reference, 4, 160, font, expected, true);
    CHECK(gfx_text_font(&actual, 4, 160, font, text, true) == width);
    CHECK(memcmp(actual_bits, expected_bits, sizeof actual_bits) == 0);
    CHECK(gfx_text_font_width(font, text) == gfx_text_font_width(font, expected));
    int first, end, expected_first, expected_end;
    gfx_text_font_ink(font, text, &first, &end);
    gfx_text_font_ink(font, expected, &expected_first, &expected_end);
    CHECK(first == expected_first && end == expected_end);
}

static void code_point_text(uint16_t cp, char text[4])
{
    memset(text, 0, 4);
    if (cp < 0x80) {
        text[0] = (char)cp;
    } else if (cp < 0x800) {
        text[0] = (char)(0xc0 | (cp >> 6));
        text[1] = (char)(0x80 | (cp & 0x3f));
    } else {
        text[0] = (char)(0xe0 | (cp >> 12));
        text[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        text[2] = (char)(0x80 | (cp & 0x3f));
    }
}

static void test_currency(void)
{
    static const uint16_t points[] = {
        0x00a2, 0x00a3, 0x00a4, 0x00a5, 0x20ac, 0x20bd, 0x20bf,
    };
    static const uint16_t absent[] = {
        0x058f, 0x060b, 0x09f2, 0x09f3, 0x0af1, 0x0bf9, 0x0e3f, 0x17db,
        0xfdfc, 0xfe69, 0xff04, 0xffe0, 0xffe1, 0xffe5, 0xffe6,
    };
    gfx_packs_clear();
    for (int family = 0; family < GFX_FAMILY_COUNT; family++) {
        gfx_font_use((gfx_family_t)family);
        for (int size = 0; size < GFX_FONT_COUNT; size++) {
            const gfx_font_t *font = gfx_font((gfx_font_id_t)size);
            CHECK(font->count == 95 + sizeof points / sizeof points[0]);
            for (int i = 1; i < font->count; i++) {
                CHECK(font->glyphs[i - 1].cp < font->glyphs[i].cp);
            }
            for (size_t point = 0; point < sizeof points / sizeof points[0]; point++) {
                const gfx_glyph_t *glyph = NULL;
                for (int i = 0; i < font->count; i++) {
                    if (font->glyphs[i].cp == points[point]) {
                        glyph = &font->glyphs[i];
                    }
                }
                CHECK(glyph != NULL);
                if (glyph == NULL) {
                    continue;
                }
                char text[4];
                code_point_text(points[point], text);
                CHECK(gfx_text_font_width(font, text) == glyph->advance * font->scale);
                CHECK(gfx_text_font_width(font, "$") > 0);
            }
            for (uint16_t cp = 0x20a0; cp <= 0x20cf; cp++) {
                if (cp == 0x20ac || cp == 0x20bd || cp == 0x20bf) {
                    continue;
                }
                char text[4];
                code_point_text(cp, text);
                check_same_text(font, text, "¤");
            }
            for (size_t point = 0; point < sizeof absent / sizeof absent[0]; point++) {
                char text[4];
                code_point_text(absent[point], text);
                check_same_text(font, text, "¤");
            }
            check_same_text(font, "é", "e");
            check_same_text(font, "中", "?");
            /* Restrict a face to '?' and '¤' to exercise currency signs normally in the base. */
            gfx_glyph_t restricted_glyphs[2];
            for (int i = 0; i < font->count; i++) {
                if (font->glyphs[i].cp == '?') {
                    restricted_glyphs[0] = font->glyphs[i];
                }
                if (font->glyphs[i].cp == 0xa4) {
                    restricted_glyphs[1] = font->glyphs[i];
                }
            }
            gfx_font_t restricted = *font;
            restricted.glyphs = restricted_glyphs;
            restricted.count = 2;
            check_same_text(&restricted, "$", "¤");
            for (size_t point = 0; point < sizeof points / sizeof points[0]; point++) {
                char text[4];
                code_point_text(points[point], text);
                check_same_text(&restricted, text, "¤");
            }
        }
    }
    gfx_font_use(GFX_FAMILY_DEPARTURE_MONO);
}

/* A limit in bytes never falls inside a character. */
static void test_text_cut(void)
{
    const char *moscow = "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2\xD0\xB0"; /* six letters, twelve bytes */
    CHECK(gfx_text_cut(moscow, 12) == 12 && gfx_text_cut(moscow, 100) == 12);
    CHECK(gfx_text_cut(moscow, 11) == 10 && gfx_text_cut(moscow, 10) == 10);
    CHECK(gfx_text_cut(moscow, 1) == 0 && gfx_text_cut("abc", 2) == 2 && gfx_text_cut("", 5) == 0);
    /* a buffer too small for the whole text holds whole characters of it */
    char small[8];
    gfx_fit_text(gfx_font_system(), moscow, 10000, small, sizeof small);
    CHECK_STR(small, "\xD0\x9C\xD0\xBE\xD1\x81");
}

static void test_text_fit(void)
{
    const gfx_font_t *font = gfx_font_system();
    int               character = gfx_text_font_width(font, "x");
    char              fitted[24];

    gfx_fit_text(font, "Berlin", 6 * character, fitted, sizeof fitted);
    CHECK_STR(fitted, "Berlin");
    /* one character short: the end is replaced by three dots */
    gfx_fit_text(font, "Saint Petersburg", 15 * character, fitted, sizeof fitted);
    CHECK_STR(fitted, "Saint Peters...");
    /* no space is left before the dots */
    gfx_fit_text(font, "Saint Petersburg", 9 * character, fitted, sizeof fitted);
    CHECK_STR(fitted, "Saint...");
    gfx_fit_text(font, "Berlin", 4 * character, fitted, sizeof fitted);
    CHECK_STR(fitted, "B...");
    /* The dots alone fit, even without a prefix. */
    gfx_fit_text(font, "Berlin", 3 * character, fitted, sizeof fitted);
    CHECK_STR(fitted, "...");
    gfx_fit_text(font, "Berlin", 3 * character - 1, fitted, sizeof fitted);
    CHECK_STR(fitted, "");
    gfx_fit_text(font, "", 0, fitted, sizeof fitted);
    CHECK_STR(fitted, "");
    /* the buffer is a limit too */
    char small[8];
    gfx_fit_text(font, "Saint Petersburg", 100 * character, small, sizeof small);
    CHECK_STR(small, "Saint P");
}

/* A fill writes bytes at a time; it leaves each pixel as gfx_pixel would, shaded or not, on a
 * viewport or on the whole buffer, at any edge, and nothing outside the rectangle. */
static void test_fill_as_pixels(void)
{
    enum { BUFFER_W = 40, BUFFER_H = 12 };
    static uint8_t filled[BUFFER_W / 8 * BUFFER_H], drawn[BUFFER_W / 8 * BUFFER_H];
    uint32_t       state = 7;
    for (int turn = 0; turn < 20000; turn++) {
        state = state * 1103515245u + 12345u;
        uint32_t random = state >> 4;
        memset(filled, (int)(random >> 20), sizeof filled);
        memcpy(drawn, filled, sizeof drawn);
        gfx_t whole_a, whole_b, view_a, view_b;
        gfx_init(&whole_a, filled, BUFFER_W, BUFFER_H);
        gfx_init(&whole_b, drawn, BUFFER_W, BUFFER_H);
        int view_x = (int)(random % 13) - 3, view_y = (int)(random / 13 % 7) - 2;
        gfx_viewport(&whole_a, &view_a, view_x, view_y, 30, 9);
        gfx_viewport(&whole_b, &view_b, view_x, view_y, 30, 9);
        gfx_t *a = turn % 2 ? &view_a : &whole_a, *b = turn % 2 ? &view_b : &whole_b;
        a->shade = b->shade = (uint8_t)(random / 91 % (GFX_SHADE_SOLID + 1));
        bool black = (random >> 11) & 1;
        state = state * 1103515245u + 12345u;
        random = state >> 4;
        int x = (int)(random % 50) - 5, y = (int)(random / 50 % 18) - 3;
        int w = (int)(random / 900 % 48) - 2, h = (int)(random / 43200 % 16) - 2;
        gfx_fill(a, x, y, w, h, black);
        for (int row = y; row < y + h; row++) {
            for (int column = x; column < x + w; column++) {
                gfx_pixel(b, column, row, black);
            }
        }
        CHECK(memcmp(filled, drawn, sizeof filled) == 0);
    }
}

/* gfx_fit_text searches for its cut; the answer is that of trying every cut from the longest
 * down, as the dots used to be fitted. */
static void fit_by_every_cut(const gfx_font_t *font, const char *text, int max_width, char *fitted,
                             size_t capacity)
{
    static const char ELLIPSIS[] = "...";
    if (capacity == 0) {
        return;
    }
    size_t whole = gfx_text_cut(text, capacity - 1);
    memcpy(fitted, text, whole);
    fitted[whole] = '\0';
    if (gfx_text_font_width(font, fitted) <= max_width) {
        return;
    }
    size_t space = capacity > sizeof ELLIPSIS ? capacity - sizeof ELLIPSIS : 0;
    for (size_t kept = strlen(text) < space ? strlen(text) : space; kept > 0; kept--) {
        if (text[kept - 1] == ' ' || gfx_is_utf8_tail(text[kept])) {
            continue;
        }
        snprintf(fitted, capacity, "%.*s%s", (int)kept, text, ELLIPSIS);
        if (gfx_text_font_width(font, fitted) <= max_width) {
            return;
        }
    }
    if (capacity >= sizeof ELLIPSIS && gfx_text_font_width(font, ELLIPSIS) <= max_width) {
        memcpy(fitted, ELLIPSIS, sizeof ELLIPSIS);
        return;
    }
    fitted[0] = '\0';
}

static void test_text_fit_as_every_cut(void)
{
    /* Letters, spaces, Cyrillic, a degree, a currency, spelled and missing signs, broken UTF-8. */
    static const char *const PIECES[] = { "a",
                                          "W",
                                          " ",
                                          "  ",
                                          "\xD0\x9C",
                                          "\xD0\xB6",
                                          "\xC3\xA9",
                                          "\xC2\xB0",
                                          "\xE2\x82\xAC",
                                          "1",
                                          "\xE2\x80\x94",
                                          "\xF0\x9F\x98\x80",
                                          "\xC3",
                                          "\x80",
                                          "\xFF",
                                          "Saint",
                                          "...",
                                          "\xE6\x97\xA5" };
    enum { PIECE_COUNT = sizeof PIECES / sizeof PIECES[0] };
    uint32_t state = 11;
    for (int turn = 0; turn < 20000; turn++) {
        char text[128] = "";
        state = state * 1103515245u + 12345u;
        uint32_t random = state >> 4;
        for (int piece = 0; piece < (int)(random % 12); piece++) {
            state = state * 1103515245u + 12345u;
            strcat(text, PIECES[(state >> 8) % PIECE_COUNT]);
        }
        gfx_font_use(random / 12 % 2 ? GFX_FAMILY_JERSEY : GFX_FAMILY_DEPARTURE_MONO);
        const gfx_font_t *font = gfx_font((gfx_font_id_t)(random / 24 % GFX_FONT_COUNT));
        size_t            capacity = random / 144 % 48;
        int               max_width = (int)(random / 6912 % 300) - 4;
        char              searched[48], tried[48];
        memset(searched, '#', sizeof searched);
        memset(tried, '#', sizeof tried);
        gfx_fit_text(font, text, max_width, searched, capacity);
        fit_by_every_cut(font, text, max_width, tried, capacity);
        /* past the terminator the buffer holds what the tries left: only the text counts */
        CHECK(capacity == 0 ? searched[0] == '#' && tried[0] == '#' : strcmp(searched, tried) == 0);
    }
    gfx_font_use(GFX_FAMILY_DEPARTURE_MONO);
}

static void test_digits_in_columns(void)
{
    gfx_font_use(GFX_FAMILY_JERSEY);
    for (int size = 0; size < GFX_FONT_COUNT; size++) {
        const gfx_font_t *font = gfx_font(size);
        int               advance = gfx_text_font_width(font, "0");
        for (char digit = '0'; digit <= '9'; digit++) {
            char text[] = { digit, '\0' };
            CHECK(gfx_text_font_width(font, text) == advance);
            CHECK(gfx_text_tabular_width(font, text) == advance);
        }
    }

    /* Jersey has tabular figures. A proportional fixture exercises the renderer padding for
     * fonts whose figures have different advances. */
    gfx_font_t  proportional = *gfx_font(GFX_FONT_HUGE);
    gfx_glyph_t glyphs[proportional.count];
    memcpy(glyphs, proportional.glyphs, sizeof glyphs);
    for (int index = 0; index < proportional.count; index++) {
        if (glyphs[index].cp == '1') {
            glyphs[index].advance -= 2;
        }
    }
    proportional.glyphs = glyphs;
    const gfx_font_t *jersey = &proportional;
    CHECK(gfx_text_font_width(jersey, "11:11") != gfx_text_font_width(jersey, "00:00"));
    CHECK(gfx_text_tabular_width(jersey, "11:11") == gfx_text_tabular_width(jersey, "00:00"));
    CHECK(gfx_text_tabular_width(jersey, "12:34") == gfx_text_tabular_width(jersey, "56:78"));
    /* what is not a digit keeps its own width */
    CHECK(gfx_text_tabular_width(jersey, "min") == gfx_text_font_width(jersey, "min"));
    /* and what is drawn is as wide as what was measured */
    static uint8_t wide_bits[400 / 8 * 120];
    gfx_t          wide;
    gfx_init(&wide, wide_bits, 400, 120);
    gfx_clear(&wide, false);
    CHECK(gfx_text_tabular(&wide, 0, 100, jersey, "11:11", true) == gfx_text_tabular_width(jersey, "11:11"));

    /* a typeface that is of one width already is not changed by it */
    gfx_font_use(GFX_FAMILY_DEPARTURE_MONO);
    const gfx_font_t *mono = gfx_font(GFX_FONT_HUGE);
    CHECK(gfx_text_tabular_width(mono, "11:11") == gfx_text_font_width(mono, "11:11"));
}

/* ---- the host's icons ---- */

#define ICON_SURFACE 100
static uint8_t icon_bits[ICON_SURFACE / 8 * ICON_SURFACE + ICON_SURFACE];

/* Whether a cell of a drawing is ink, as tools/perinkpheral icons packs it: a row in whole bytes. */
static bool art_ink(const gfx_icon_drawing_t *drawing, int row, int column)
{
    const uint8_t *at = GFX_ICON_BITS + drawing->at + row * ((drawing->cells + 7) / 8);
    return (at[column / 8] >> (7 - column % 8)) & 1;
}

/* What gfx_draw_icon draws at `cell` pixels a cell of the eleven is `drawing`, each
 * of its cells a square of `scale` pixels. */
static bool drawn_from(gfx_icon_id_t id, int cell, const gfx_icon_drawing_t *drawing, int scale)
{
    gfx_t surface;
    gfx_init(&surface, icon_bits, ICON_SURFACE, ICON_SURFACE);
    gfx_clear(&surface, false);
    gfx_draw_icon(&surface, id, 0, 0, cell, true);
    for (int y = 0; y < drawing->cells * scale; y++) {
        for (int x = 0; x < drawing->cells * scale; x++) {
            if (gfx_get(&surface, x, y) != art_ink(drawing, y / scale, x / scale)) {
                return false;
            }
        }
    }
    return true;
}

static void test_icons(void)
{
    int without_eleven = 0, wrong = 0;
    for (int id = 0; id < GFX_ICON_COUNT; id++) {
        const gfx_icon_drawing_t *drawings = GFX_ICON_ART[id].drawings;
        without_eleven += drawings[0].cells != 11;
        /* At two pixels a cell the eleven is drawn, at four the 22 when there is one, at
         * eight the 44: every line two pixels, whatever the size. */
        wrong += !drawn_from((gfx_icon_id_t)id, 2, &drawings[0], 2);
        if (drawings[1].cells == 22) {
            wrong += !drawn_from((gfx_icon_id_t)id, 4, &drawings[1], 2);
        }
        if (drawings[2].cells == 44) {
            wrong += !drawn_from((gfx_icon_id_t)id, 8, &drawings[2], 2);
        }
        /* at one pixel a cell nothing finer fits than the eleven */
        wrong += !drawn_from((gfx_icon_id_t)id, 1, &drawings[0], 1);
    }
    CHECK(without_eleven == 0);
    CHECK(wrong == 0);

    /* Finer copies of the project mark must not change its pixel geometry at
     * sizes that are not multiples of 22 or 44, especially the 99-pixel notice. */
    for (int cell = 1; cell <= 9; cell++) {
        CHECK(drawn_from(GFX_ICON_UPDATE, cell, &GFX_ICON_ART[GFX_ICON_UPDATE].drawings[0], cell));
        gfx_icon_ink_t mark_ink;
        CHECK(gfx_icon_ink(GFX_ICON_UPDATE, cell, &mark_ink));
        CHECK(mark_ink.first_x == cell && mark_ink.last_x == 10 * cell - 1);
        CHECK(mark_ink.first_y == cell && mark_ink.last_y == 10 * cell - 1);
    }

    /* Where an icon has ink is where it was drawn. */
    gfx_icon_ink_t ink;
    CHECK(gfx_icon_ink(GFX_ICON_PLUS, 2, &ink));
    CHECK(ink.first_x == 4 && ink.last_x == 17 && ink.first_y == 4 && ink.last_y == 17);
}

int main(void)
{
    test_currency();
    test_icons();
    test_digits_in_columns();
    test_picture();
    test_picture_as_pixels();
    test_degree_sign();
    test_in_latin();
    test_text_cut();
    test_glyph_pack();
    test_text_fit();
    test_text_fit_as_every_cut();
    test_clear_and_pixel();
    test_fill_frame();
    test_fill_as_pixels();
    test_viewport();
    test_line();
    test_text_square();
    test_text_font();
    test_text_font_scaled();
    REPORT();
}
