/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Drawing the land. A row of the land is up to 63 rows of decoding away, and a row of pixels
 * of an azimuthal map crosses hundreds of rows of land, so pixels are visited in the land's
 * order, not the screen's: a band of 32 screen rows at a time, a cursor walks each column of
 * it in the direction its land rows grow, and each block of land is decoded once a band while
 * the cursors waiting on its rows are answered. A column whose latitude turns - one near a
 * pole - gets two cursors. On the world map a pixel's land row follows its screen row alone, so
 * a row of pixels is read across one land row instead. What a pixel is (land or sea) is kept in
 * the surface itself until the map is done; the coastline and the shades are then put on row by
 * row, a byte of the surface at a time.
 *
 * Projection: an azimuthal pixel's land cell is computed exactly every 8 pixels and in between
 * interpolated, except in a square of the grid whose centre interpolation would put more than
 * a tenth of a pixel off - near a pole, where longitude turns fast - where every pixel is
 * computed. Interpolated, a column's land rows are straight between the grid's rows, so where
 * they turn is found at those rows alone.
 */
#include "map.h"
#include "map_water.h"
#include "map_relief.h"

#include <string.h>

#include "map_land.h"

#define BAND         32
#define GRID         8
#define GRID_ROWS    (BAND / GRID + 1)
#define GRID_COLUMNS ((MAP_WIDTH_MAX - 1) / GRID + 2)
#define NONE         0xFFFF
#define FRACTION     MAP_CELL_FRACTION_BITS
#define CELLS_ACROSS ((int32_t)MAP_LAND_WIDTH << FRACTION)
/* Longitude turning more than this across a square of the grid - 1/8 radian, 21600 / 16 pi
 * cells - is too near a pole to be unwrapped and interpolated at all. */
#define EXACT_SPREAD ((int32_t)430 << FRACTION)
/* Metres a cell is tall: 2 pi R / 21600. */
#define CELL_M       1853
/* How far interpolation may move a pixel's centre: a tenth of a pixel. */
#define TOLERANCE    10

_Static_assert(MAP_LAND_WIDTH == 21600 && MAP_LAND_HEIGHT == 10800, "map_geo.c counts one arc-minute cells");

typedef struct {
    uint8_t  y, last; /* rows of the band: where it is, where it stops */
    uint16_t next;
    uint16_t column; /* the land column of the pixel it waits with */
} cursor_t;

typedef struct {
    map_land_t land;
    uint16_t   block_head[MAP_LAND_BLOCKS];
    uint16_t   row_head[MAP_LAND_BLOCK_ROWS];
    int32_t    grid[GRID_ROWS][GRID_COLUMNS][2]; /* row, column of the grid's pixels */
    uint8_t    exact[GRID_ROWS - 1][GRID_COLUMNS - 1];
    cursor_t   cursors[2 * MAP_WIDTH_MAX];
} scratch_t;

_Static_assert(sizeof(scratch_t) <= MAP_SCRATCH_BYTES, "MAP_SCRATCH_BYTES holds the renderer's scratch");

typedef struct {
    gfx_t            *g;
    const map_view_t *view;
    map_frame_t       frame;
    scratch_t        *s;
    int               x0, x1;   /* the visible columns of the rectangle */
    int               band_top; /* rows from the rectangle's top */
    int               grid_x0, grid_y0;
    int64_t           allowed; /* how far an interpolated centre may be off, in cells << FRACTION */
    /* The world's cells a pixel, CELLS_ACROSS / 2 / w and CELLS_ACROSS / 4 / h, as whole + part / size */
    int32_t col_whole, col_part, row_whole, row_part;
} drawing_t;

static int32_t unwrap(int32_t column, int32_t near)
{
    if (column - near > CELLS_ACROSS / 2) {
        return column - CELLS_ACROSS;
    }
    if (near - column > CELLS_ACROSS / 2) {
        return column + CELLS_ACROSS;
    }
    return column;
}

static void prepare_grid(drawing_t *d, int y1)
{
    scratch_t *s = d->s;
    d->grid_x0 = d->x0 / GRID;
    d->grid_y0 = d->band_top / GRID;
    int columns = (d->x1 - 1) / GRID + 2 - d->grid_x0;
    int rows = (y1 - 1) / GRID + 2 - d->grid_y0;
    for (int gy = 0; gy < rows; gy++) {
        for (int gx = 0; gx < columns; gx++) {
            map_pixel_cell(d->view, &d->frame, (d->grid_x0 + gx) * GRID, (d->grid_y0 + gy) * GRID,
                           &s->grid[gy][gx][0], &s->grid[gy][gx][1]);
        }
    }
    for (int gy = 0; gy + 1 < rows; gy++) {
        for (int gx = 0; gx + 1 < columns; gx++) {
            int32_t first = s->grid[gy][gx][1], low = first, high = first;
            int32_t corners[3] = { s->grid[gy][gx + 1][1], s->grid[gy + 1][gx][1],
                                   s->grid[gy + 1][gx + 1][1] };
            for (int corner = 0; corner < 3; corner++) {
                int32_t column = unwrap(corners[corner], first);
                low = column < low ? column : low;
                high = column > high ? column : high;
            }
            if (high - low > EXACT_SPREAD) {
                s->exact[gy][gx] = true;
                continue;
            }
            /* the square's centre, exactly and as interpolated */
            int32_t row, column;
            map_pixel_cell(d->view, &d->frame, (d->grid_x0 + gx) * GRID + GRID / 2,
                           (d->grid_y0 + gy) * GRID + GRID / 2, &row, &column);
            int64_t mean_row = ((int64_t)s->grid[gy][gx][0] + s->grid[gy][gx + 1][0] +
                                s->grid[gy + 1][gx][0] + s->grid[gy + 1][gx + 1][0]) /
                               4;
            int64_t mean_column = ((int64_t)first + unwrap(corners[0], first) + unwrap(corners[1], first) +
                                   unwrap(corners[2], first)) /
                                  4;
            int64_t off_row = row - mean_row, off_column = unwrap(column, first) - mean_column;
            off_row = off_row < 0 ? -off_row : off_row;
            off_column = off_column < 0 ? -off_column : off_column;
            /* a column is narrower by the cosine of its latitude */
            off_column = (off_column * map_row_cosine(row)) >> 30;
            s->exact[gy][gx] = off_row > d->allowed || off_column > d->allowed;
        }
    }
}

/* The land cell of a pixel of the rectangle: its row and column. */
static void cell_position(const drawing_t *d, int px, int py, int32_t *row, int32_t *column)
{
    int32_t          r, c;
    const scratch_t *s = d->s;
    MAP_TALLY(cells);
    int gx = px / GRID - d->grid_x0, gy = py / GRID - d->grid_y0;
    if (d->view->projection == MAP_WORLD) {
        /* map_pixel_cell's cell in 32 bits: the C6 divides 64 bits in software, and this ran for
         * every pixel. With map_view_is_valid's sizes the products stay under 800 * 400 and
         * 21600 * 512. */
        int32_t across = 2 * px + 1, down = 2 * py + 1;
        c = across * d->col_whole + across * d->col_part / d->view->w;
        r = down * d->row_whole + down * d->row_part / d->view->h;
    } else if (s->exact[gy][gx]) {
        map_pixel_cell(d->view, &d->frame, px, py, &r, &c);
    } else {
        int dx = px % GRID, dy = py % GRID;
        int w00 = (GRID - dx) * (GRID - dy), w10 = dx * (GRID - dy), w01 = (GRID - dx) * dy, w11 = dx * dy;
        const int32_t *p00 = s->grid[gy][gx], *p10 = s->grid[gy][gx + 1];
        const int32_t *p01 = s->grid[gy + 1][gx], *p11 = s->grid[gy + 1][gx + 1];
        r = (p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11) >> 6;
        c = (p00[1] * w00 + unwrap(p10[1], p00[1]) * w10 + unwrap(p01[1], p00[1]) * w01 +
             unwrap(p11[1], p00[1]) * w11) >>
            6;
        c = c < 0 ? c + CELLS_ACROSS : c >= CELLS_ACROSS ? c - CELLS_ACROSS : c;
    }
    *row = r;
    *column = c;
}

static void cell_at(const drawing_t *d, int px, int py, int *row, int *column)
{
    int32_t r, c;
    cell_position(d, px, py, &r, &c);
    r >>= FRACTION;
    *row = r < 0 ? 0 : r >= MAP_LAND_HEIGHT ? MAP_LAND_HEIGHT - 1 : r;
    *column = c >> FRACTION;
}

static int row_at(const drawing_t *d, int px, int py)
{
    int row, column;
    cell_at(d, px, py, &row, &column);
    return row;
}

static void push(uint16_t *head, cursor_t *cursors, int index)
{
    cursors[index].next = *head;
    *head = (uint16_t)index;
}

/* Puts a cursor with the block its pixel's land row is in. */
static void wait_in_block(drawing_t *d, int index, int px)
{
    int       row, column;
    cursor_t *cursor = &d->s->cursors[index];
    cell_at(d, px, d->band_top + cursor->y, &row, &column);
    cursor->column = (uint16_t)column;
    push(&d->s->block_head[row / MAP_LAND_BLOCK_ROWS], d->s->cursors, index);
}

/* The next row of a column to sample for changes of its land row: the next row when pixels are
 * computed (`every`), else the grid's next row or the band's last, interpolated linearly between
 * samples. */
static int next_sample_row(int y, int y1, bool every)
{
    int knot = (y / GRID + 1) * GRID;
    return every ? y + 1 : knot < y1 - 1 ? knot : y < y1 - 1 ? y1 - 1 : y1;
}

/* The cursors of a column of the band: from its lowest land row outwards when its latitude
 * peaks inside the band, towards its highest when it dips, else one along it. */
static void start_column(drawing_t *d, int index, int y0, int y1)
{
    int px = d->x0 + index;
    int columns = d->x1 - d->x0;
    int lowest = y0, highest = y0, low = row_at(d, px, y0), high = low;
    if (d->view->projection != MAP_WORLD) {
        bool is_exact = false;
        for (int gy = y0 / GRID; gy <= (y1 - 1) / GRID; gy++) {
            is_exact = is_exact || d->s->exact[gy - d->grid_y0][px / GRID - d->grid_x0];
        }
        for (int y = next_sample_row(y0, y1, is_exact); y < y1; y = next_sample_row(y, y1, is_exact)) {
            int row = row_at(d, px, y);
            if (row < low) {
                low = row;
                lowest = y;
            }
            if (row > high) {
                high = row;
                highest = y;
            }
        }
    }
    int starts[2], ends[2], count = 0;
    if (lowest > y0 && lowest < y1 - 1) {
        starts[count] = lowest;
        ends[count++] = y1 - 1;
        starts[count] = lowest - 1;
        ends[count++] = y0;
    } else if (highest > y0 && highest < y1 - 1) {
        starts[count] = y0;
        ends[count++] = highest;
        starts[count] = y1 - 1;
        ends[count++] = highest + 1;
    } else if (lowest == y0) {
        starts[count] = y0;
        ends[count++] = y1 - 1;
    } else {
        starts[count] = y1 - 1;
        ends[count++] = y0;
    }
    for (int k = 0; k < count; k++) {
        int cursor = index + k * columns;
        d->s->cursors[cursor].y = (uint8_t)(starts[k] - d->band_top);
        d->s->cursors[cursor].last = (uint8_t)(ends[k] - d->band_top);
        wait_in_block(d, cursor, px);
    }
}

/* The byte of the surface's buffer that holds a pixel of the rectangle. Only for the visible
 * part, which map_draw has cut to the surface's clip: no pixel of it needs clipping. */
static uint8_t *buffer_byte(const drawing_t *d, int px, int py, uint8_t *bit)
{
    int buffer_x = d->g->origin_x + d->view->x + px, buffer_y = d->g->origin_y + d->view->y + py;
    *bit = gfx_bit_of(buffer_x);
    return &d->g->bits[buffer_y * d->g->stride + (buffer_x >> 3)];
}

/* What a pixel is, held in the surface until the band is done: ink for land. */
static void store_pixel(drawing_t *d, int px, int py, bool is_land)
{
    uint8_t  bit;
    uint8_t *byte = buffer_byte(d, px, py, &bit);
    *byte = is_land ? (uint8_t)(*byte & ~bit) : (uint8_t)(*byte | bit);
}

/* Answers a cursor's pixel from the row just read, and the pixels after it while their land
 * is on that row; then puts the cursor where its next pixel waits: a later row of this block,
 * or a later block. */
static void walk(drawing_t *d, int index, int block, int read, int *pending)
{
    scratch_t      *s = d->s;
    int             columns = d->x1 - d->x0;
    int             px = d->x0 + (index < columns ? index : index - columns);
    cursor_t       *cursor = &s->cursors[index];
    int             count;
    const uint16_t *row = map_land_row(&s->land, &count);
    int             column = cursor->column;
    for (;;) {
        MAP_TALLY(pixels);
        store_pixel(d, px, d->band_top + cursor->y, map_land_at(row, count, column));
        if (cursor->y == cursor->last) {
            return;
        }
        cursor->y += cursor->last > cursor->y ? 1 : -1;
        int land_row;
        cell_at(d, px, d->band_top + cursor->y, &land_row, &column);
        /* a row behind the one read is a rounding wobble a row or so back: the row read answers */
        if (land_row > read) {
            /* rows only grow along a cursor, so this one waits */
            cursor->column = (uint16_t)column;
            if (land_row / MAP_LAND_BLOCK_ROWS == block) {
                int at = land_row % MAP_LAND_BLOCK_ROWS;
                push(&s->row_head[at], s->cursors, index);
                *pending = at > *pending ? at : *pending;
            } else {
                push(&s->block_head[land_row / MAP_LAND_BLOCK_ROWS], s->cursors, index);
            }
            return;
        }
    }
}

/* The world's band. A pixel's land row there follows its screen row alone and its column its
 * screen column alone, both growing, so each row of pixels is one land row read across: the
 * same answers as the cursors', without a search a pixel. */
static void draw_world_band(drawing_t *d, int y0, int y1)
{
    scratch_t *s = d->s;
    int        width = d->x1 - d->x0;
    uint16_t  *columns = (uint16_t *)s->cursors; /* the land column of each visible pixel */
    _Static_assert(sizeof s->cursors >= MAP_WIDTH_MAX * sizeof(uint16_t), "a land column a pixel");
    for (int x = 0; x < width; x++) {
        int row, column;
        cell_at(d, d->x0 + x, y0, &row, &column);
        columns[x] = (uint16_t)column;
    }
    int read = -1, block = -1;
    for (int py = y0; py < y1; py++) {
        int row = row_at(d, d->x0, py);
        if (row / MAP_LAND_BLOCK_ROWS != block) {
            block = row / MAP_LAND_BLOCK_ROWS;
            map_land_start(&s->land, block);
            read = block * MAP_LAND_BLOCK_ROWS - 1;
        }
        while (read < row && map_land_next(&s->land)) {
            read++;
        }
        int             count;
        const uint16_t *land = map_land_row(&s->land, &count);
        uint8_t         mask;
        uint8_t        *byte = buffer_byte(d, d->x0, py, &mask);
        int             passed = 0; /* transitions at or before the column: land when odd */
        for (int x = 0; x < width; x++) {
            MAP_TALLY(pixels);
            while (passed < count && land[passed] <= columns[x]) {
                passed++;
            }
            *byte = (passed & 1) ? (uint8_t)(*byte & ~mask) : (uint8_t)(*byte | mask);
            mask >>= 1;
            if (mask == 0) {
                mask = 0x80;
                byte++;
            }
        }
    }
}

static void draw_band(drawing_t *d, int y0, int y1)
{
    scratch_t *s = d->s;
    int        columns = d->x1 - d->x0;
    if (d->view->projection == MAP_WORLD) {
        draw_world_band(d, y0, y1);
        return;
    }
    prepare_grid(d, y1);
    memset(s->block_head, 0xFF, sizeof s->block_head);
    for (int index = 0; index < columns; index++) {
        start_column(d, index, y0, y1);
    }
    for (int block = 0; block < MAP_LAND_BLOCKS; block++) {
        if (s->block_head[block] == NONE) {
            continue;
        }
        memset(s->row_head, 0xFF, sizeof s->row_head);
        int pending = -1;
        for (uint16_t index = s->block_head[block]; index != NONE;) {
            uint16_t next = s->cursors[index].next;
            int      row, column;
            cell_at(d, d->x0 + (index < columns ? index : index - columns), d->band_top + s->cursors[index].y,
                    &row, &column);
            int at = row % MAP_LAND_BLOCK_ROWS;
            push(&s->row_head[at], s->cursors, index);
            pending = at > pending ? at : pending;
            index = next;
        }
        s->block_head[block] = NONE;
        map_land_start(&s->land, block);
        for (int at = 0; at <= pending && map_land_next(&s->land); at++) {
            while (s->row_head[at] != NONE) {
                uint16_t index = s->row_head[at];
                s->row_head[at] = s->cursors[index].next;
                walk(d, index, block, block * MAP_LAND_BLOCK_ROWS + at, &pending);
            }
        }
    }
}

static int display_shade(int shade, bool dither)
{
    return dither ? shade : shade < GFX_SHADE_SOLID / 2 ? 0 : GFX_SHADE_SOLID;
}

/* The pixels of a byte of the buffer that a shade inks on a row, as gfx_pixel would put them: the
 * dither repeats every four columns, so every byte of the row is the same. */
static uint8_t shade_byte(int shade, bool dither, int buffer_y)
{
    int     shown = display_shade(shade, dither);
    uint8_t inked = 0;
    for (int k = 0; k < 8 && shade > 0; k++) {
        inked |= gfx_shade_inks(shown, k, buffer_y) ? (uint8_t)(0x80 >> k) : 0;
    }
    return inked;
}

/* The land of a row of the rectangle as the bands left it, in the buffer's bytes: a bit set for
 * land, and for every pixel of those bytes outside the rectangle's visible part. */
static void read_row(const drawing_t *d, int py, int first, int bytes, const uint8_t *visible, uint8_t *row)
{
    const uint8_t *from = &d->g->bits[(d->g->origin_y + d->view->y + py) * d->g->stride + first];
    for (int i = 0; i < bytes; i++) {
        row[i] = (uint8_t)(~from[i] | ~visible[i]);
    }
}

/* Shades and the coastline, eight pixels at a time. Past the visible part a neighbour is taken
 * to be the pixel itself, so a coast is not drawn along the map's edges. */
static void finish(drawing_t *d, int y0, int y1, bool dither)
{
    int       buffer_x0 = d->g->origin_x + d->view->x + d->x0, buffer_x1 = buffer_x0 + d->x1 - d->x0;
    int       first = buffer_x0 >> 3, bytes = ((buffer_x1 - 1) >> 3) - first + 1;
    uint8_t  *rows = (uint8_t *)d->s->cursors;
    uint8_t  *visible = rows, *above = rows + bytes, *here = rows + 2 * bytes, *below = rows + 3 * bytes;
    bool      coast = (d->view->flags & MAP_COASTLINE) != 0;
    bool      relief = (d->view->flags & MAP_RELIEF) != 0;
    const int land = d->view->land, sea = d->view->sea;
    _Static_assert(sizeof d->s->cursors >= 4 * (MAP_WIDTH_MAX / 8 + 2), "four rows of bytes");
    memset(visible, 0xFF, (size_t)bytes);
    visible[0] &= (uint8_t)(0xFF >> (buffer_x0 & 7));
    visible[bytes - 1] &= (uint8_t)(0xFF << (7 - ((buffer_x1 - 1) & 7)));
    read_row(d, y0, first, bytes, visible, here);
    memcpy(above, here, (size_t)bytes);
    for (int py = y0; py < y1; py++) {
        if (relief && d->view->projection != MAP_WORLD && (py == y0 || py % BAND == 0)) {
            d->band_top = py / BAND * BAND;
            int end = d->band_top + BAND;
            prepare_grid(d, end < y1 ? end : y1);
        }
        if (py + 1 < y1) {
            read_row(d, py + 1, first, bytes, visible, below);
        } else {
            memcpy(below, here, (size_t)bytes);
        }
        int      buffer_y = d->g->origin_y + d->view->y + py;
        uint8_t  land_ink = shade_byte(land, dither, buffer_y), sea_ink = shade_byte(sea, dither, buffer_y);
        uint8_t *out = &d->g->bits[buffer_y * d->g->stride + first];
        for (int i = 0; i < bytes; i++) {
            uint8_t is_land = here[i] & visible[i];
            uint8_t west = (uint8_t)(here[i] >> 1 | (i > 0 ? here[i - 1] << 7 : 0x80));
            uint8_t east = (uint8_t)(here[i] << 1 | (i + 1 < bytes ? here[i + 1] >> 7 : 1));
            uint8_t is_coast = coast ? (uint8_t)(is_land & ~(above[i] & below[i] & west & east)) : 0;
            uint8_t inland = is_land & (uint8_t)~is_coast;
            uint8_t inked = (uint8_t)(is_coast | (visible[i] & ~is_land & sea_ink));
            if (!relief) {
                inked |= inland & land_ink;
            } else {
                for (int k = 0; k < 8; k++) {
                    if (!(inland & (0x80 >> k))) {
                        continue;
                    }
                    int32_t row, column;
                    int     buffer_x = (first + i) * 8 + k;
                    cell_position(d, buffer_x - d->g->origin_x - d->view->x, py, &row, &column);
                    int shade = map_relief_shade(row, column, land);
                    if (shade > 0 && gfx_shade_inks(display_shade(shade, dither), buffer_x, buffer_y)) {
                        inked |= (uint8_t)(0x80 >> k);
                    }
                }
            }
            out[i] = (uint8_t)((out[i] & ~visible[i]) | (~inked & visible[i]));
        }
        uint8_t *spare = above;
        above = here;
        here = below;
        below = spare;
    }
}

void map_draw(gfx_t *g, const map_view_t *view, bool dither, void *scratch)
{
    drawing_t d = { .g = g, .view = view, .s = scratch };
    int       left = g->clip_x0 - g->origin_x - view->x, right = g->clip_x1 - g->origin_x - view->x;
    int       top = g->clip_y0 - g->origin_y - view->y, bottom = g->clip_y1 - g->origin_y - view->y;
    d.x0 = left > 0 ? left : 0;
    d.x1 = right < view->w ? right : view->w;
    int y0 = top > 0 ? top : 0, y1 = bottom < view->h ? bottom : view->h;
    if (d.x0 >= d.x1 || y0 >= y1) {
        return;
    }
    if (view->projection != MAP_WORLD) {
        map_frame(view, &d.frame);
        d.allowed = ((int64_t)view->m_per_px << FRACTION) / (TOLERANCE * CELL_M);
    } else {
        d.col_whole = CELLS_ACROSS / 2 / view->w;
        d.col_part = CELLS_ACROSS / 2 % view->w;
        d.row_whole = CELLS_ACROSS / 4 / view->h;
        d.row_part = CELLS_ACROSS / 4 % view->h;
    }
    for (d.band_top = y0 / BAND * BAND; d.band_top < y1; d.band_top += BAND) {
        int from = d.band_top > y0 ? d.band_top : y0;
        int to = d.band_top + BAND < y1 ? d.band_top + BAND : y1;
        draw_band(&d, from, to);
    }
    finish(&d, y0, y1, dither);
    if (view->flags & (MAP_LAKES | MAP_RIVERS)) {
        map_draw_water(g, view, display_shade(view->land, dither), display_shade(view->sea, dither), scratch);
    }
}

/* ---- rings ---- */

/* A piece of the ring in the rectangle's pixels, clipped to it (Cohen-Sutherland). */
static void piece(gfx_t *g, const map_view_t *view, int64_t x0, int64_t y0, int64_t x1, int64_t y1)
{
    int64_t right = view->w - 1, bottom = view->h - 1;
    for (int turn = 0; turn < 8; turn++) {
        int out0 = (x0 < 0) | (x0 > right) << 1 | (y0 < 0) << 2 | (y0 > bottom) << 3;
        int out1 = (x1 < 0) | (x1 > right) << 1 | (y1 < 0) << 2 | (y1 > bottom) << 3;
        if ((out0 | out1) == 0) {
            gfx_draw_line(g, view->x + (int)x0, view->y + (int)y0, view->x + (int)x1, view->y + (int)y1,
                          true);
            return;
        }
        if (out0 & out1) {
            return;
        }
        int     out = out0 ? out0 : out1;
        int64_t x, y;
        if (out & 8) {
            x = x0 + (x1 - x0) * (bottom - y0) / (y1 - y0);
            y = bottom;
        } else if (out & 4) {
            x = x0 + (x1 - x0) * (0 - y0) / (y1 - y0);
            y = 0;
        } else if (out & 2) {
            y = y0 + (y1 - y0) * (right - x0) / (x1 - x0);
            x = right;
        } else {
            y = y0 + (y1 - y0) * (0 - x0) / (x1 - x0);
            x = 0;
        }
        if (out == out0) {
            x0 = x;
            y0 = y;
        } else {
            x1 = x;
            y1 = y;
        }
    }
}

static void piece256(gfx_t *g, const map_view_t *view, int64_t x0, int64_t y0, int64_t x1, int64_t y1)
{
    piece(g, view, x0 >> 8, y0 >> 8, x1 >> 8, y1 >> 8);
}

#define RING_PIECES 256

void map_draw_ring(gfx_t *g, const map_view_t *view, int32_t lat_e6, int32_t lon_e6, int32_t radius_m)
{
    map_frame_t frame = { 0 };
    if (view->projection != MAP_WORLD) {
        map_frame(view, &frame);
    }
    int32_t ax, ay, bx, by;
    bool    had = map_ring_point(view, &frame, lat_e6, lon_e6, radius_m, 0, RING_PIECES, &ax, &ay);
    int64_t width256 = (int64_t)view->w * 256;
    for (int index = 1; index <= RING_PIECES; index++) {
        bool has = map_ring_point(view, &frame, lat_e6, lon_e6, radius_m, index % RING_PIECES, RING_PIECES,
                                  &bx, &by);
        if (had && has) {
            int64_t across = (int64_t)bx - ax;
            if (view->projection == MAP_WORLD && (across > width256 / 2 || -across > width256 / 2)) {
                /* through the edge: to it, and on from the other side */
                int64_t edge = across > 0 ? 0 : width256;
                int64_t shifted = across > 0 ? bx - width256 : bx + width256;
                int64_t y = ay + (by - ay) * (edge - ax) / (shifted - ax);
                piece256(g, view, ax, ay, edge, y);
                piece256(g, view, width256 - edge, y, bx, by);
            } else {
                piece256(g, view, ax, ay, bx, by);
            }
        }
        if (has) {
            ax = bx;
            ay = by;
        }
        had = has;
    }
}
