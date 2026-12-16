/* SPDX-License-Identifier: MIT */
#include "map_water.h"
#include "map_water_data.h"

enum {
    MICRODEGREES_PER_CENTIDEGREE = 10000,
    POLE = 9000,
    HALF_TURN = 18000,
    FULL_TURN = 36000,
    METRES_PER_CENTIDEGREE = 1100,
    MIN_SHORE_SPAN = 3 /* At least four pixels including both ends. */
};

typedef struct {
    int16_t x, y;
} point_t;

typedef struct {
    point_t points[MAP_WATER_MAX_POINTS];
    int16_t crossings[MAP_WATER_MAX_POINTS];
} water_scratch_t;
_Static_assert(sizeof(water_scratch_t) <= MAP_SCRATCH_BYTES, "water shares the basemap scratch");

typedef struct {
    int lat, lon, lat_pad, lon_pad;
} bounds_t;

/* A conservative bounding box of the visible spherical cap, in hundredths of a degree.
 * At a pole every longitude can be in view. */
static bounds_t bounds_of(const map_view_t *view)
{
    int lat = view->lat_e6 / MICRODEGREES_PER_CENTIDEGREE;
    int pad = (view->w + view->h) * view->m_per_px / (2 * METRES_PER_CENTIDEGREE) + 2;
    int pole = POLE - (lat < 0 ? -lat : lat) - pad;
    return (bounds_t){ lat, view->lon_e6 / MICRODEGREES_PER_CENTIDEGREE, pad,
                       pole > 0 ? pad * POLE / pole + 2 : HALF_TURN };
}

static bool in_view(const map_water_path_t *path, bounds_t b)
{
    int delta = (path->west + path->east) / 2 - b.lon;
    if (delta < 0) {
        delta = -delta;
    }
    if (delta > HALF_TURN) {
        delta = FULL_TURN - delta;
    }
    return path->north >= b.lat - b.lat_pad && path->south <= b.lat + b.lat_pad &&
           delta <= b.lon_pad + (path->east - path->west + 1) / 2;
}

static int coordinate(const uint8_t **bytes, int previous)
{
    const uint8_t *p = *bytes;
    if (*p == 128) {
        *bytes = p + 3;
        return (int16_t)(p[1] | (uint16_t)p[2] << 8);
    }
    *bytes = p + 1;
    return previous + (int8_t)*p;
}

static void fill_ring(gfx_t *g, water_scratch_t *work, int count, int top, int bottom)
{
    for (int y = top < 0 ? 0 : top; y < bottom && y < g->h; y++) {
        int used = 0;
        for (int i = 0, j = count - 1; i < count; j = i++) {
            point_t a = work->points[j], b = work->points[i];
            if ((a.y > y) == (b.y > y)) {
                continue;
            }
            /* in 32 bits when the product fits, as the C6 divides 64 bits in software */
            int64_t across = (int64_t)(y - a.y) * (b.x - a.x);
            int     x = a.x + (across > INT32_MIN && across <= INT32_MAX ? (int32_t)across / (b.y - a.y)
                                                                         : (int)(across / (b.y - a.y)));
            int     k = used++;
            while (k && work->crossings[k - 1] > x) {
                work->crossings[k] = work->crossings[k - 1];
                k--;
            }
            work->crossings[k] = x;
        }
        for (int i = 1; i < used; i += 2) {
            int first = work->crossings[i - 1];
            gfx_fill(g, first, y, work->crossings[i] - first + 1, 1, true);
        }
    }
}

void map_draw_water(gfx_t *g, const map_view_t *view, int land, int sea, void *scratch)
{
    gfx_t area;
    gfx_viewport(g, &area, view->x, view->y, view->w, view->h);
    if (area.clip_x0 == area.clip_x1 || area.clip_y0 == area.clip_y1) {
        return;
    }
    water_scratch_t *work = scratch;
    map_frame_t      frame = { 0 };
    bounds_t         bounds = bounds_of(view);
    bool             world = view->projection == MAP_WORLD;
    if (!world) {
        map_frame(view, &frame);
    }
    /* Natural Earth's river ranks go from 1 (major rivers) to 6 (local rivers). */
    int rank = world ? 1 : view->m_per_px <= 2500 ? 6 : view->m_per_px <= 10000 ? 4 : 2;
    for (unsigned i = 0; i < map_water_path_count; i++) {
        const map_water_path_t *path = &map_water_paths[i];
        bool                    river = path->kind == MAP_RIVER;
        if (!(view->flags & (river ? MAP_RIVERS : MAP_LAKES)) || (river && path->rank > rank) ||
            (!world && !in_view(path, bounds))) {
            continue;
        }
        /* Hide shapes smaller than one world-map pixel. */
        if (world && (path->east - path->west) * view->w < FULL_TURN &&
            (path->north - path->south) * view->h < HALF_TURN) {
            continue;
        }
        const uint8_t *bytes = map_water_coordinates + path->offset;
        int            lon = path->west, lat = path->south, top = INT16_MAX, bottom = INT16_MIN;
        int            left = INT16_MAX, right = INT16_MIN;
        bool           visible = true;
        for (int j = 0; j < path->count; j++) {
            lon = coordinate(&bytes, lon);
            lat = coordinate(&bytes, lat);
            int32_t x, y;
            if (!map_project_place(view, &frame, lat * MICRODEGREES_PER_CENTIDEGREE,
                                   lon * MICRODEGREES_PER_CENTIDEGREE, &x, &y)) {
                visible = false;
                break;
            }
            work->points[j] = (point_t){ x, y };
            if (x < left) {
                left = x;
            }
            if (x > right) {
                right = x;
            }
            if (y < top) {
                top = y;
            }
            if (y > bottom) {
                bottom = y;
            }
        }
        if (!visible || bottom < 0 || top >= view->h || right < 0 || left >= view->w) {
            continue;
        }
        if (river) {
            area.shade = land < GFX_SHADE_SOLID / 2 ? GFX_SHADE_SOLID : 0;
        } else {
            area.shade = path->kind == MAP_ISLAND ? land : sea;
            fill_ring(&area, work, path->count, top, bottom);
            if ((view->flags & MAP_COASTLINE) &&
                (right - left >= MIN_SHORE_SPAN || bottom - top >= MIN_SHORE_SPAN)) {
                area.shade = GFX_SHADE_SOLID;
            }
        }
        for (int j = river ? 1 : 0; j < path->count; j++) {
            point_t a = work->points[j ? j - 1 : path->count - 1], b = work->points[j];
            gfx_draw_line(&area, a.x, a.y, b.x, b.y, true);
        }
    }
}
