// Map regions past the world raster (docs/region-paint.md, "Past the world raster"). The game finds which map region
// a point is in with main+0x18108c (x0 = the world raster object: cells at +8, width and height at +16 and +20; x1 = the
// point, x at +0 and z at +8): one byte per 10 m cell, centered on the world's origin, and a point outside the raster
// reads its edge cell. Land a mod places far from Mira (the globe's pole chart around x 40 km) therefore had no region
// of its own: it took whatever region the nearest edge cell holds.
//
// A mod gives such land its regions with a second raster of its own placement, a "chart": zone/chart.json in the mod
// says where it lies ({"origin": [x0, z0], "cell": c, "size": [w, h]}: cell (0, 0)'s corner in meters, the cell in
// meters, the size in cells), and paint files in the world raster's own format (zone/chart/<any>.json, runs of
// [row, col, len, region], region a number or "@region:<name>") paint it. A cell no mod paints holds 0. The manifest
// of the highest mod that has one is used; the paint files of every enabled mod are put on it lowest priority first
// (each mod's in the order of their names without ".json"), so a higher mod's cell wins, as on the world raster. A
// region name, or a number the mod's own files use for a region it was given another for, is painted with the number
// mod ids handed out (bdat_raster_names_from_ids, as for the world raster). A lower mod with a chart.json of its own
// that differs from the one in use is left out of the chart: its runs are for another place.
//
// At the entry of main+0x18108c (recomp/regions.py FAR_ZONE) region_far_zone answers for a point outside the world
// raster that falls on a painted chart cell, and leaves every other point to the game: inside the world raster the
// game's answer never changes. The chart is built at the first lookup past the world raster and again after the
// enabled mods change; a rebuild with the same result keeps the chart in use.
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

typedef struct {
    double x0, z0;
    uint32_t cell, w, h;
    uint8_t *cells;   // w x h, row by row (row = z)
} Chart;

static PlatMutex lock = PLAT_MUTEX_INIT;
static Chart *chart;               // the chart in use; NULL when no mod has one. A rebuild that differs replaces it
                                   // and keeps the old one: a lookup on another thread may still read it (a mods
                                   // change is rare, and an unchanged rebuild is freed at once)
static uint32_t built_for;         // the romfs_mods generation it was built for
static int built;                  // 1 once any chart (or none) was built
static int off = -1;               // XCX_FAR_ZONE=0, read once
static uint32_t seen[8];           // regions logged since the last build: each once (256 bits)

typedef struct {
    char name[260];
} Name;

typedef struct {
    Name *v;
    int n, cap;
} Names;

static int add_name(const char *name, void *ctx) {
    Names *l = ctx;
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 16;
        Name *v = realloc(l->v, (size_t)cap * sizeof *v);
        if (!v) return 0;
        l->v = v, l->cap = cap;
    }
    snprintf(l->v[l->n++].name, sizeof l->v[0].name, "%s", name);
    return 1;
}

// Paint files in the order of their names without ".json", letter case aside: the world raster's order
// (runtime/bdat_merge.c paint_by_stem), so "ice" comes before "ice-2" there and here.
static int by_stem(const void *a, const void *b) {
    const char *x = ((const Name *)a)->name, *y = ((const Name *)b)->name;
    size_t nx = strlen(x) - 5, ny = strlen(y) - 5;   // plat_file_list gave only names ending ".json"
    for (size_t i = 0;; i++) {
        int cx = i < nx ? (unsigned char)x[i] : 0, cy = i < ny ? (unsigned char)y[i] : 0;
        cx = cx >= 'A' && cx <= 'Z' ? cx + 32 : cx, cy = cy >= 'A' && cy <= 'Z' ? cy + 32 : cy;
        if (cx != cy || !cx) return cx - cy;
    }
}

// Mod i's zone/chart.json, read: 1 read, 0 none, -1 there but not a manifest (the reason logged).
static int manifest(const char *dir, const char *id, double o[2], uint32_t *cell, uint32_t *w, uint32_t *h) {
    char path[1400], why[300];
    snprintf(path, sizeof path, "%s/%s/romfs/zone/chart.json", dir, id);
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    if (!data) return 0;
    int ok = bdat_chart_manifest(data, (size_t)size, o, cell, w, h, why, sizeof why);
    if (!ok) rt_log("far zone: %s: left out: %s", path, why);
    free(data);
    return ok ? 1 : -1;
}

static Chart *build(void) {
    const char *dir = romfs_mods_dir();
    char ids[ROMFS_MODS_MAX][65], path[1400], why[300];
    int n = dir ? romfs_mods_enabled(ids, ROMFS_MODS_MAX) : 0;
    Chart *c = NULL;
    int top = -1;
    for (int i = 0; i < n && top < 0; i++) {   // the highest mod with a manifest
        double o[2];
        uint32_t cell, w, h;
        if (manifest(dir, ids[i], o, &cell, &w, &h) != 1) continue;
        if (!(c = calloc(1, sizeof *c)) || !(c->cells = calloc((size_t)w * h, 1))) {
            free(c);
            rt_log("far zone: no memory for a %ux%u chart", w, h);
            return NULL;
        }
        c->x0 = o[0], c->z0 = o[1], c->cell = cell, c->w = w, c->h = h;
        top = i;
        rt_log("far zone: chart of mod %s: %ux%u cells of %u m from (%.1f, %.1f)", ids[i], w, h, cell, o[0], o[1]);
    }
    if (!c) return NULL;
    uint64_t t0 = plat_now_ms();
    BdatInput in[ROMFS_MODS_MAX];   // only ids and nids: the numbers each mod was given, for its paint files
    memset(in, 0, sizeof in);
    for (int i = n - 1; i >= 0; i--) {   // lowest priority first: a higher mod's cell wins
        double o[2];
        uint32_t cell, w, h;
        int m = i > top ? manifest(dir, ids[i], o, &cell, &w, &h) : 0;
        if (m < 0 || (m && !(o[0] == c->x0 && o[1] == c->z0 && cell == c->cell && w == c->w && h == c->h))) {
            rt_log("far zone: mod %s: left out: its zone/chart.json is not the one in use (mod %s's)", ids[i], ids[top]);
            continue;
        }
        Names l = {0};
        snprintf(path, sizeof path, "%s/%s/romfs/zone/chart", dir, ids[i]);
        if (!plat_dir_exists(path)) continue;
        if (!plat_file_list(path, ".json", add_name, &l)) {
            rt_log("far zone: %s: left out: its files could not be listed", path);
            free(l.v);
            continue;
        }
        qsort(l.v, (size_t)l.n, sizeof *l.v, by_stem);
        in[i].ids = mod_ids_of(ids[i], &in[i].nids);
        for (int k = 0; k < l.n; k++) {
            char file[1700];
            snprintf(file, sizeof file, "%s/%s", path, l.v[k].name);
            uint64_t size = 0;
            uint8_t *data = plat_file_read(file, &size);
            BdatPaintCount count;
            if (!data) {
                rt_log("far zone: %s: left out: it could not be read", file);
                continue;
            }
            if (bdat_raster_paint(c->cells, c->w, c->h, data, (size_t)size, bdat_raster_names_from_ids, in, i, NULL,
                                  0, NULL, &count, why, sizeof why))
                rt_log("far zone: %s: %u cell(s) painted%s", file, count.cells,
                       count.outside ? " (some runs past the chart's edge, cut)" : "");
            else
                rt_log("far zone: %s: left out: %s", file, why);
            free(data);
        }
        free((void *)in[i].ids);
        free(l.v);
    }
    size_t painted = 0, all = (size_t)c->w * c->h;
    for (size_t k = 0; k < all; k++) painted += c->cells[k] != 0;
    rt_log("far zone: chart ready, %zu of %zu cell(s) painted, in %llu ms", painted, all,
           (unsigned long long)(plat_now_ms() - t0));
    return c;
}

static int same(const Chart *a, const Chart *b) {
    if (!a || !b) return a == b;
    return a->x0 == b->x0 && a->z0 == b->z0 && a->cell == b->cell && a->w == b->w && a->h == b->h &&
           !memcmp(a->cells, b->cells, (size_t)a->w * a->h);
}

static Chart *current(void) {
    uint32_t gen = romfs_mods_generation();
    if (__atomic_load_n(&built, __ATOMIC_ACQUIRE) && __atomic_load_n(&built_for, __ATOMIC_RELAXED) == gen)
        return __atomic_load_n(&chart, __ATOMIC_ACQUIRE);
    plat_mutex_lock(&lock);
    // A caller that read an older generation before another built a newer one keeps the newer chart: only a newer
    // generation builds again (the mods' list only moves forward), as runtime/minimap_tiles.c does.
    if (!built || (int32_t)(gen - built_for) > 0) {
        Chart *c = build();
        if (same(c, chart)) {
            if (c) free(c->cells);
            free(c);
        } else {
            __atomic_store_n(&chart, c, __ATOMIC_RELEASE);
        }
        memset(seen, 0, sizeof seen);
        __atomic_store_n(&built_for, gen, __ATOMIC_RELAXED);
        __atomic_store_n(&built, 1, __ATOMIC_RELEASE);
    }
    Chart *c = chart;
    plat_mutex_unlock(&lock);
    return c;
}

// The world raster's cell for v as main+0x18108c finds it, unclamped: the coordinate truncated to whole meters, then
// divided by 10 toward zero, plus half the size (an arithmetic shift, the game's rounding). The game's conversion
// gives 0 for NaN (the center cell, inside), and a coordinate too large to convert is outside here (-1).
static int64_t game_cell(float v, int32_t size) {
    if (v != v) v = 0;
    if (!(v > -2e9f && v < 2e9f)) return -1;
    int32_t m = (int32_t)v;
    return (int64_t)(m / 10) + ((size + (size < 0)) >> 1);
}

int region_far_zone(Cpu *c) {
    int o = __atomic_load_n(&off, __ATOMIC_RELAXED);
    if (o < 0) __atomic_store_n(&off, o = !rt_knob("FAR_ZONE", "1"), __ATOMIC_RELAXED);
    if (o) return 0;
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
    // Each region once per build, for tests and bug reports: the lookup has many callers (missions, the minimap, the
    // region writer), so logging every change could log several lines a frame.
    uint32_t bit = 1u << (v & 31);
    if (!(__atomic_load_n(&seen[v >> 5], __ATOMIC_RELAXED) & bit) &&
        !(__atomic_fetch_or(&seen[v >> 5], bit, __ATOMIC_RELAXED) & bit))
        rt_log("far zone: (%.0f, %.0f) is chart cell %.0f, %.0f: region %u%s", x, z, fc, fr, v,
               v ? "" : " (not painted: the game's edge cell)");
    if (!v) return 0;   // not painted: the game's edge cell, as before
    c->x[0] = v;
    return 1;
}
