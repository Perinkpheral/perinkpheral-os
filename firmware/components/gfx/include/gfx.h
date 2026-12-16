/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A drawing surface over a 1 bpp framebuffer: row-major, MSB is the left pixel, 1 = white, the
 * format the SSD1683 takes. A surface is the whole buffer or a viewport into it with its own
 * origin and size; nothing drawn through it lands outside. Pure, host-tested. */
typedef struct {
    uint8_t *bits;
    int      stride; /* bytes per row of the buffer */
    int      w;      /* the surface's own size: lay out against these */
    int      h;
    int      origin_x; /* where the surface's 0,0 is in the buffer */
    int      origin_y;
    /* The writable part of the buffer, x1/y1 exclusive. Always inside the buffer and never
     * inverted: set only by gfx_init and gfx_viewport. */
    int clip_x0;
    int clip_y0;
    int clip_x1;
    int clip_y1;
    /* How dark "black" comes out: GFX_SHADE_SOLID, or less: then only that many of every sixteen
     * pixels are inked, in a fixed pattern, and the eye reads a grey. 0 draws paper. */
    uint8_t shade;
} gfx_t;

#define GFX_SHADE_SOLID 16

/* Whether a pixel at this place in the buffer is inked at a shade. The 4 x 4 Bayer matrix: at
 * shade s a pixel is inked where its entry is below s. Indexed by the pixel's place in the
 * buffer, so that two shaded shapes side by side continue one pattern. */
static inline bool gfx_shade_inks(int shade, int buffer_x, int buffer_y)
{
    static const uint8_t DITHER[4][4] = {
        { 0, 8, 2, 10 },
        { 12, 4, 14, 6 },
        { 3, 11, 1, 9 },
        { 15, 7, 13, 5 },
    };
    return shade >= GFX_SHADE_SOLID || DITHER[buffer_y & 3][buffer_x & 3] < shade;
}

/* A 1-bit picture is rows of whole bytes, the leftmost pixel in the highest bit. */
static inline int gfx_row_bytes(int width)
{
    return (width + 7) / 8;
}

/* The bit of a column within its byte. */
static inline uint8_t gfx_bit_of(int column)
{
    return (uint8_t)(0x80 >> (column & 7));
}

/* True for a byte of UTF-8 that continues a character begun earlier. */
static inline bool gfx_is_utf8_tail(char byte)
{
    return ((unsigned char)byte & 0xC0) == 0x80;
}

/* The whole buffer. w must be a multiple of 8; bits holds w / 8 * h bytes. */
void gfx_init(gfx_t *g, uint8_t *bits, int w, int h);

/* A w x h surface whose 0,0 is at x,y of the parent. It shares the parent's buffer and never
 * draws outside the parent. */
void gfx_viewport(const gfx_t *parent, gfx_t *view, int x, int y, int w, int h);

/* Fills the surface, not the buffer under it. */
void gfx_clear(gfx_t *g, bool black);

/* Exchanges ink and paper inside the surface, independent of its drawing shade. */
void gfx_invert(gfx_t *g);

/* Pixels outside the surface are ignored. */
void gfx_pixel(gfx_t *g, int x, int y, bool black);

/* True for black; false outside the surface. */
bool gfx_get(const gfx_t *g, int x, int y);

void gfx_fill(gfx_t *g, int x, int y, int w, int h, bool black);

/* A black rectangle outline of the given thickness, inside x,y,w,h. */
void gfx_frame(gfx_t *g, int x, int y, int w, int h, int thickness, bool black);

/* A black line one pixel wide, both ends included. */
void gfx_draw_line(gfx_t *g, int x0, int y0, int x1, int y1, bool black);

/* A picture as the build (tools/perinkpheral) writes it: a byte of cells wide, a byte of cells
 * tall, then a bit per cell: 1 is ink, the leftmost in the high bit, each row padded to a byte.
 * Drawn with `cell` pixels per cell, so one drawing serves several sizes. */
#define GFX_PICTURE_HEADER 2
int  gfx_picture_width(const uint8_t *picture);
int  gfx_picture_height(const uint8_t *picture);
int  gfx_picture_bytes(const uint8_t *picture); /* header and all */
void gfx_draw_picture(gfx_t *g, int x, int y, const uint8_t *picture, int cell, bool black);

/* The square font (font_square.c), the wordmark's: every glyph is a square on a grid of three
 * strokes and two gaps, `scale` pixels per stroke (scale 5 gives the 27 px original); no
 * ascenders or descenders, lower case in the same square. Proportional: a glyph is as wide as
 * its ink, spaced `tracking` pixels from the next. y is the top of the square. */
int gfx_text_sq_height(int scale);

int gfx_text_sq_ex(gfx_t *g, int x, int y, const char *utf8, int scale, bool black, int tracking);

int gfx_text_sq_width_ex(const char *utf8, int scale, int tracking);

/* Bitmap fonts rasterized by tools/perinkpheral font (Departure Mono for everything but the
 * logo). Glyph bits: 1 = ink, MSB left, rows padded to a byte. The pen sits on the baseline;
 * `top` is the glyph's rise above it. */
typedef struct {
    uint16_t cp;
    uint8_t  w;
    uint8_t  h;
    int8_t   left;
    int8_t   top;
    uint8_t  advance;
    uint32_t offset; /* into bits */
} gfx_glyph_t;

/* A font is a set of glyphs and the pixels per dot: a pixel font drawn larger is the same dots,
 * bigger. The metrics here are in dots; the functions below return pixels. */
typedef struct {
    uint8_t            ascent;
    uint8_t            descent;
    const gfx_glyph_t *glyphs; /* sorted by cp */
    int                count;
    const uint8_t     *bits;
    uint8_t            scale; /* pixels per dot, at least 1 */
    uint8_t            face;  /* a gfx_face_t: whose glyphs a pack adds to */
} gfx_font_t;

/* The drawings the fonts are made of: every size of a family is one of them at some scale. A
 * glyph pack carries more glyphs for some of them. */
typedef enum {
    GFX_FACE_DEPARTURE_11,
    GFX_FACE_JERSEY_10,
    GFX_FACE_JERSEY_15,
    GFX_FACE_JERSEY_20,
    GFX_FACE_JERSEY_25,
    GFX_FACE_COUNT,
} gfx_face_t;

/* Glyph packs (tools/perinkpheral glyph-packs): letters beyond ASCII, added to the fonts while
 * the device runs. A pack is used in place: it must stay there, at an address that is a
 * multiple of 4, and holds glyphs for one or several faces. What neither a font nor a pack has
 * is spelled in ASCII by a table, or drawn as "?". */
#define GFX_PACK_NAME_MAX  11
#define GFX_PACK_FACES_MAX 12
/* The size of the pack at `data` if it is valid within `available` bytes, else 0. */
size_t      gfx_pack_bytes(const void *data, size_t available);
bool        gfx_pack_add(const void *data, size_t available);
const char *gfx_pack_name(const void *data);
void        gfx_packs_clear(void);

/* UTF-8 text with the baseline at y; code points the font lacks draw as
 * '?'. Returns the advance in pixels. */
int gfx_text_font(gfx_t *g, int x, int y, const gfx_font_t *font, const char *utf8, bool black);

int gfx_text_font_width(const gfx_font_t *font, const char *utf8);

/* Where the ink of the text begins and ends, in pixels from the pen at its start: to place a
 * text by its ink rather than by glyph advance. Both 0 for a text with no ink. */
void gfx_text_font_ink(const gfx_font_t *font, const char *utf8, int *first, int *end);
/* The same with the digits in columns, as gfx_text_tabular() draws them. */
void gfx_text_tabular_ink(const gfx_font_t *font, const char *utf8, int *first, int *end);

/* The same with the digits in columns: each takes the advance of the widest of the ten and is
 * centred in it, so a changing number does not shift what is beside it. In a font whose digits
 * have one width already this is gfx_text_font(). */
int gfx_text_tabular(gfx_t *g, int x, int y, const gfx_font_t *font, const char *utf8, bool black);
int gfx_text_tabular_width(const gfx_font_t *font, const char *utf8);

/* `text` as it fits into `max_width`: whole, or its start followed by "...", or nothing when not
 * even that fits. `fitted` takes up to `capacity` bytes with the terminator. ASCII. */
void gfx_fit_text(const gfx_font_t *font, const char *text, int max_width, char *fitted, size_t capacity);

/* The fonts in the firmware: Departure Mono, drawn on an 11 px grid and shown at whole
 * multiples of it. Each has all of printable ASCII. */
typedef enum {
    GFX_FONT_TEXT,    /* 22 px: the host's text */
    GFX_FONT_MEDIUM,  /* 33 px */
    GFX_FONT_LARGE,   /* 44 px */
    GFX_FONT_DISPLAY, /* 66 px */
    GFX_FONT_HUGE,    /* 110 px */
    GFX_FONT_SMALL,   /* 11 px: the bitmap as it is drawn; for what stands beside larger text */
    GFX_FONT_COUNT,
} gfx_font_id_t;

/* The typeface of all of the above: the user's choice. Departure Mono, monospaced, is the
 * default; Jersey is heavier and its letters have their own widths. The sizes of one map to the
 * sizes of the other. */
typedef enum {
    GFX_FAMILY_DEPARTURE_MONO,
    GFX_FAMILY_JERSEY,
    GFX_FAMILY_COUNT,
} gfx_family_t;

void         gfx_font_use(gfx_family_t family);
gfx_family_t gfx_font_family(void);

/* NULL for an id that is not one of the above. */
const gfx_font_t *gfx_font(gfx_font_id_t id);

/* GFX_FONT_TEXT, for the host's own screens. */
const gfx_font_t *gfx_font_system(void);

/* From the top of a line to its baseline. */
static inline int gfx_font_ascent(const gfx_font_t *font)
{
    return font->ascent * font->scale;
}

/* The line height: the ascent plus the descent, scaled. */
static inline int gfx_font_height(const gfx_font_t *font)
{
    return (font->ascent + font->descent) * font->scale;
}

/* How far capitals and digits rise above the baseline. */
int gfx_font_cap_height(const gfx_font_t *font);

/* Text is UTF-8, and a limit in bytes must not fall inside a character: returns the length of
 * the longest prefix of `text` of at most `max_bytes` that ends between characters. */
size_t gfx_text_cut(const char *text, size_t max_bytes);

/* Copies `text` (NULL: none) into a field of `size` bytes, terminated: as much as fits, cut
 * between characters. */
void gfx_text_copy(char *field, size_t size, const char *text);

#ifdef __cplusplus
}
#endif
