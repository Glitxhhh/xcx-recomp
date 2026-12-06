// Map regions past the world raster (docs/region-paint.md, "Past the world raster"). The game finds which map region
// a point is in with main+0x18108c (x0 = the world raster object: cells at +8, width and height at +16 and +20; x1 = the
// point, x at +0 and z at +8): one byte per 10 m cell, centred on the world's origin, and a point outside the raster
// reads its edge cell. Land a mod places far from Mira (the globe's pole chart around x 40 km) therefore had no region
// of its own: it took whatever region the nearest edge cell holds.
//
// A mod gives such land its regions with a second raster of its own placement, a "chart": zone/chart.json in the mod
// says where it lies ({"origin": [x0, z0], "cell": c, "size": [w, h]}: cell (0, 0)'s corner in metres, the cell in
// metres, the size in cells), and paint files in the world raster's own format (zone/chart/<any>.json, runs of
// [row, col, len, region], region a number or "@region:<name>") paint it. A cell no mod paints holds 0. The manifest
// of the highest mod that has one is used; the paint files of every enabled mod are put on it lowest priority first
// (each mod's in name order), so a higher mod's cell wins, as on the world raster.
//
// At the entry of main+0x18108c (recomp/regions.py FAR_ZONE) region_far_zone answers for a point outside the world
// raster that falls on a painted chart cell, and leaves every other point to the game: inside the world raster the
// game's answer never changes. The chart is built at the first lookup and again after the enabled mods change.
// XCX_FAR_ZONE=0 turns it off.
#include "regions.h"
#include "bdat_merge.h"
#include "cfg.h"
#include "host.h"
#include "mod_ids.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAIN_BASE 0x7000000000ull

typedef struct {
    double x0, z0;
    uint32_t cell, w, h;
    uint8_t *cells;   // w x h, row by row (row = z)
} Chart;

static PlatMutex lock = PLAT_MUTEX_INIT;
static Chart *chart;               // the chart in use; NULL when no mod has one (replaced, never freed: a lookup on
                                   // another thread may still read the old one; a mods change is rare)
static uint32_t built_for = ~0u;   // the romfs_mods generation it was built for
static int off = -1;

typedef struct {
    char name[260];
} Name;

static int add_name(const char *name, void *ctx) {
    struct { Name *v; int n, cap; } *l = ctx;
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 16;
        Name *v = realloc(l->v, (size_t)cap * sizeof *v);
        if (!v) return 0;
        l->v = v, l->cap = cap;
    }
    snprintf(l->v[l->n++].name, sizeof l->v[0].name, "%s", name);
    return 1;
}

static int by_name(const void *a, const void *b) {
    const char *x = ((const Name *)a)->name, *y = ((const Name *)b)->name;
    for (; *x && *y; x++, y++) {
        int cx = *x >= 'A' && *x <= 'Z' ? *x + 32 : *x, cy = *y >= 'A' && *y <= 'Z' ? *y + 32 : *y;
        if (cx != cy) return cx - cy;
    }
    return (unsigned char)*x - (unsigned char)*y;
}

// "@region:<name>" in a mod's paint file: the number its mod.json name was given (mod ids); plain numbers stay as
// written (a far region's number is the mod ids' hand-out, so a mod names it).
static int region_name(void *ctx, int mod, const char *name, uint32_t *number) {
    char (*ids)[65] = ctx;
    if (!name) return 0;
    return mod_ids_number(ids[mod], BDAT_ID_REGION, name, number);
}

static Chart *build(void) {
    const char *dir = romfs_mods_dir();
    char ids[ROMFS_MODS_MAX][65], path[1400], why[300];
    int n = dir ? romfs_mods_enabled(ids, ROMFS_MODS_MAX) : 0;
    Chart *c = NULL;
    int from = -1;
    for (int i = 0; i < n && from < 0; i++) {   // the highest mod with a manifest
        snprintf(path, sizeof path, "%s/%s/romfs/zone/chart.json", dir, ids[i]);
        uint64_t size = 0;
        uint8_t *data = plat_file_read(path, &size);
        if (!data) continue;
        double o[2];
        uint32_t cell, w, h;
        if (bdat_chart_manifest(data, (size_t)size, o, &cell, &w, &h, why, sizeof why)) {
            if (!(c = calloc(1, sizeof *c)) || !(c->cells = calloc((size_t)w * h, 1))) {
                free(c);
                free(data);
                rt_log("far zone: no memory for a %ux%u chart", w, h);
                return NULL;
            }
            c->x0 = o[0], c->z0 = o[1], c->cell = cell, c->w = w, c->h = h;
            from = i;
            rt_log("far zone: chart of mod %s: %ux%u cells of %u m from (%.1f, %.1f)", ids[i], w, h, cell, o[0], o[1]);
        } else {
            rt_log("far zone: %s: left out: %s", path, why);
        }
        free(data);
    }
    if (!c) return NULL;
    uint32_t painted = 0;
    for (int i = n - 1; i >= 0; i--) {   // lowest priority first: a higher mod's cell wins
        struct { Name *v; int n, cap; } l = {0};
        snprintf(path, sizeof path, "%s/%s/romfs/zone/chart", dir, ids[i]);
        if (!plat_dir_exists(path) || !plat_file_list(path, ".json", add_name, &l)) {
            free(l.v);
            continue;
        }
        qsort(l.v, (size_t)l.n, sizeof *l.v, by_name);
        for (int k = 0; k < l.n; k++) {
            char file[1700];
            snprintf(file, sizeof file, "%s/%s", path, l.v[k].name);
            uint64_t size = 0;
            uint8_t *data = plat_file_read(file, &size);
            BdatPaintCount count;
            if (!data) continue;
            if (bdat_raster_paint(c->cells, c->w, c->h, data, (size_t)size, region_name, ids, i, NULL, 0, NULL,
                                  &count, why, sizeof why)) {
                painted += count.cells;
                rt_log("far zone: %s: %u cell(s) painted%s", file, count.cells,
                       count.outside ? " (some runs past the chart's edge, cut)" : "");
            } else {
                rt_log("far zone: %s: left out: %s", file, why);
            }
            free(data);
        }
        free(l.v);
    }
    if (from >= 0) rt_log("far zone: chart ready, %u cell(s) painted", painted);
    return c;
}

static Chart *current(void) {
    uint32_t gen = romfs_mods_generation();
    if (__atomic_load_n(&built_for, __ATOMIC_ACQUIRE) == gen) return __atomic_load_n(&chart, __ATOMIC_ACQUIRE);
    plat_mutex_lock(&lock);
    if (built_for != gen) {
        __atomic_store_n(&chart, build(), __ATOMIC_RELEASE);
        __atomic_store_n(&built_for, gen, __ATOMIC_RELEASE);
    }
    Chart *c = chart;
    plat_mutex_unlock(&lock);
    return c;
}

// The world raster's cell for v as main+0x18108c finds it, unclamped: the coordinate truncated to whole metres, then
// divided by 10 toward zero, plus half the size (an arithmetic shift, the game's rounding).
static int64_t game_cell(float v, int32_t size) {
    if (!(v > -2e9f && v < 2e9f)) return -1;
    int32_t m = (int32_t)v;
    return (int64_t)(m / 10) + ((size + (size < 0)) >> 1);
}

int region_far_zone(Cpu *c) {
    if (off < 0) off = !rt_knob("FAR_ZONE", "1");
    if (off) return 0;
    uint64_t r = c->x[0], p = c->x[1];
    if (!r || !p || !LD64(r + 8)) return 0;
    int32_t w = (int32_t)LD32(r + 16), h = (int32_t)LD32(r + 20);
    uint32_t xb = (uint32_t)LD32(p), zb = (uint32_t)LD32(p + 8);
    float x, z;
    memcpy(&x, &xb, 4);
    memcpy(&z, &zb, 4);
    int64_t col = game_cell(x, w), row = game_cell(z, h);
    if (col >= 0 && col < w && row >= 0 && row < h) return 0;   // inside the world raster: the game's answer
    Chart *ch = current();
    if (!ch) return 0;
    double fc = floor(((double)x - ch->x0) / ch->cell), fr = floor(((double)z - ch->z0) / ch->cell);
    if (!(fc >= 0 && fc < ch->w && fr >= 0 && fr < ch->h)) return 0;
    uint8_t v = ch->cells[(size_t)fr * ch->w + (size_t)fc];
    static uint8_t last;
    if (v != __atomic_exchange_n(&last, v, __ATOMIC_RELAXED))   // each change once, for tests and bug reports
        rt_log("far zone: (%.0f, %.0f) is chart cell %.0f, %.0f: region %u%s", x, z, fc, fr, v,
               v ? "" : " (not painted: the game's edge cell)");
    if (!v) return 0;   // not painted: the game's edge cell, as before
    c->x[0] = v;
    return 1;
}
