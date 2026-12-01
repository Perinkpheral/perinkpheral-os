/* SPDX-License-Identifier: MIT */
#include <stdio.h>

#include "gfx.h"
#include "departure_11.h"
#include "jersey_10.h"
#include "jersey_15.h"
#include "jersey_20.h"
#include "jersey_25.h"

/* Native gfx output; enlarge each pixel three times when converting the PBM to PNG. */
#define WIDTH  800
#define HEIGHT 896
static uint8_t frame[WIDTH / 8 * HEIGHT];

int main(void)
{
    gfx_t surface;
    gfx_init(&surface, frame, WIDTH, HEIGHT);
    gfx_clear(&surface, false);
    static const struct {
        const char       *name;
        const gfx_font_t *font;
        int               scale;
    } rows[] = {
        { "Departure Mono 11", &departure_11, 1 },
        { "Departure Mono 22", &departure_11, 2 },
        { "Departure Mono 33", &departure_11, 3 },
        { "Departure Mono 44", &departure_11, 4 },
        { "Jersey 10", &jersey_10, 1 },
        { "Jersey 15", &jersey_15, 1 },
        { "Jersey 20", &jersey_20, 1 },
        { "Jersey 25", &jersey_25, 1 },
    };
    for (size_t row = 0; row < sizeof rows / sizeof rows[0]; row++) {
        gfx_font_t font = *rows[row].font;
        font.scale = rows[row].scale;
        int baseline = 48 + (int)row * 110;
        gfx_text_font(&surface, 12, baseline, &departure_11, rows[row].name, true);
        gfx_text_font(&surface, 160, baseline, &font, "$ ¢ £ ¥ € ₽ ₿ ¤", true);
        int width = gfx_text_font(&surface, 160, baseline + 50, &font, "₹ ₩ ₺", true);
        gfx_text_font(&surface, 160 + width + 36, baseline + 50, &font, "PBO", true);
    }
    printf("P4\n%d %d\n", WIDTH, HEIGHT);
    for (size_t byte = 0; byte < sizeof frame; byte++) {
        putchar((uint8_t)~frame[byte]);
    }
    return ferror(stdout) ? 1 : 0;
}
