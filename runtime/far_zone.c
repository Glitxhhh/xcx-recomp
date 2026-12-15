// Map regions past the world raster (docs/region-paint.md, "Past the world raster"). The game finds which map region a
// point is in with main+0x18108c (x0 = the world raster object: cells at +8, width and height at +16 and +20; x1 = the
// point, x at +0 and z at +8): one byte per 10 m cell, centered on the world's origin, and a point outside the raster
// reads its edge cell. Without a chart, land a mod places far from Mira (the globe's pole chart around x 40 km) takes
// whatever region the nearest edge cell holds.
//
// A mod gives such land its regions with a second raster of its own placement, a "chart": zone/chart.json in the mod
// says where it lies ({"origin": [x0, z0], "cell": c, "size": [w, h]}: cell (0, 0)'s corner in meters, the cell in
// meters, the size in cells), and paint files in the world raster's own format (zone/chart/<any>.json, runs of [row,
// col, len, region], region a number or "@region:<name>") paint it. A cell no mod paints holds 0. The manifest of the
// highest mod that has one is used. Every other mod's paint files are put on it with the world raster's rules
// (bdat_raster_layers: lowest priority first, each mod's files by name, numbers from mod ids), unless that mod has a
// zone/chart.json of its own that is not the one in use: its runs are for another place.
//
// At the entry of main+0x18108c (recomp/regions.py FAR_ZONE) region_far_zone answers for a point outside the world
// raster that falls on a painted chart cell whose region this boot set up (region_known), and leaves every other point
// to the game: inside the world raster the game's answer never changes. The chart is built once a boot, at the first
// lookup past the world raster, from the mods the game started with (romfs_mods_started), their files as they are then:
// like the world raster and the regions, a change of the mods applies at the next start. Files are found as the romfs
// walk and strict mode find them: in <mod>/romfs, no links followed, and below it in any letter case. XCX_FAR_ZONE=0
// (far_zone in xcx.ini) turns it off.
#include "regions.h"
#include "bdat_merge.h"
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
static Chart *chart;     // the chart; NULL when no mod has one
static int built;        // 1 once it was built (or found to be none)
static int off = -1;     // XCX_FAR_ZONE=0, read once
static uint32_t seen[2][8]; // regions logged, [0] answered or not painted, [1] not set up: each once a boot

// A line for the log with no control characters: a file name or a reason quoting a paint file can't start a line of
// its own (a fake "far zone:" or "regions:" line).
static void say(const char *line) {
    char buf[700];
    snprintf(buf, sizeof buf, "%s", line);
    for (char *c = buf; *c; c++)
        if ((unsigned char)*c < 0x20) *c = ' ';
    rt_log("far zone: %s", buf);
}

static void note(void *ctx, const char *line) {
    (void)ctx;
    say(line);
}

// A folder's entry by name, letter case aside (the folders mods ship differ between systems), into out. A link is no
// entry: the romfs walk and strict mode don't follow one, so a file behind one is no file of the mod's. Of two entries
// that differ only in case (a case-sensitive file system), the first listed is used.
typedef struct {
    const char *want;
    int kind;
    char *out;
    size_t cap;
    int found;
} Find;

static int find_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Find *f = ctx;
    if (kind != f->kind) return 1;
    const char *a = name, *b = f->want;
    for (; *a && *b; a++, b++)
        if ((*a >= 'A' && *a <= 'Z' ? *a + 32 : *a) != *b) break;
    if (*a || *b) return 1;
    f->found = snprintf(f->out, f->cap, "%s", name) < (int)f->cap;
    return 0;
}

// dir/<want> (want in lower case) in any letter case: 1 found (the path in out), 0 not.
static int find(const char *dir, const char *want, int kind, char *out, size_t cap) {
    char name[400];
    Find f = {want, kind, name, sizeof name, 0};
    plat_fs_list(dir, find_entry, &f);
    return f.found && snprintf(out, cap, "%s/%s", dir, name) < (int)cap;
}

// Mod id's zone/chart.json: 1 read (into o, cell, w, h), 0 none, -1 there but not a manifest (the reason logged).
// The chart folder's path goes to folder ("" when there is none).
static int manifest(const char *dir, const char *id, double o[2], uint32_t *cell, uint32_t *w, uint32_t *h,
                    char *folder, size_t cap) {
    char romfs[1300], zone[1400], path[1500], why[300];
    folder[0] = 0;
    if (snprintf(romfs, sizeof romfs, "%s/%s/romfs", dir, id) >= (int)sizeof romfs) {
        rt_log("far zone: mod %s: left out: its folder's path is too long", id);
        return 0;
    }
    if (plat_fs_kind(romfs) != PLAT_FS_DIR || !find(romfs, "zone", PLAT_FS_DIR, zone, sizeof zone)) return 0;
    if (!find(zone, "chart", PLAT_FS_DIR, folder, cap)) folder[0] = 0;
    if (!find(zone, "chart.json", PLAT_FS_FILE, path, sizeof path)) return 0;
    int64_t fs = plat_file_size(path);
    uint64_t size = 0;
    uint8_t *data = fs >= 0 && fs <= 4096 ? plat_file_read(path, &size) : NULL;
    int ok = data && bdat_chart_manifest(data, (size_t)size, o, cell, w, h, why, sizeof why);
    free(data);
    if (!ok) {
        snprintf(path, sizeof path, "mod %s: left out of the chart: its zone/chart.json %s", id,
                 !data ? "can't be read or is not a short JSON file" : why);
        say(path);
    }
    return ok ? 1 : -1;
}

// A mod's paint files (*.json in its chart folder, letter case aside) for bdat_raster_layers.
typedef struct {
    BdatJson *v;
    int n, cap, oom;
    const char *folder, *id;
} Paint;

static int add_paint(const char *name, int kind, uint64_t size, void *ctx) {
    Paint *p = ctx;
    size_t len = strlen(name);
    if (kind != PLAT_FS_FILE || len < 6) return 1;
    const char *e = name + len - 5;
    if (!(e[0] == '.' && (e[1] | 32) == 'j' && (e[2] | 32) == 's' && (e[3] | 32) == 'o' && (e[4] | 32) == 'n'))
        return 1;
    char path[1800], line[600];
    // One file that can't be used is left out alone, with a line, as on the world raster
    // (runtime/bdat_merge_serve.c and bdat_raster_paint's "bigger than" reason).
    const char *bad = snprintf(path, sizeof path, "%s/%s", p->folder, name) >= (int)sizeof path ? "its path is too long"
                      : size > BDAT_PAINT_MAX ? "bigger than 64 MiB" : NULL;
    if (bad) {
        snprintf(line, sizeof line, "left out: %s: paint file %s: %s", p->id, name, bad);
        say(line);
        return 1;
    }
    if (p->n == p->cap) {
        int cap = p->cap ? p->cap * 2 : 16;
        BdatJson *v = realloc(p->v, (size_t)cap * sizeof *v);
        if (!v) {
            p->oom = 1;
            return 0;
        }
        p->v = v, p->cap = cap;
    }
    uint64_t got = 0;
    uint8_t *data = plat_file_read(path, &got);
    char *stem = malloc(len - 4);
    if (!data || !stem) {
        free(data);
        free(stem);
        snprintf(line, sizeof line, "left out: %s: paint file %s: it can't be read", p->id, name);
        say(line);
        return 1;
    }
    memcpy(stem, name, len - 5);
    stem[len - 5] = 0;
    p->v[p->n++] = (BdatJson){stem, data, (size_t)got};
    return 1;
}

static Chart *build(void) {
    const char *dir = romfs_mods_dir();
    char ids[ROMFS_MODS_MAX][65], folders[ROMFS_MODS_MAX][1400], line[400];
    int n = dir ? romfs_mods_started(ids, ROMFS_MODS_MAX) : 0;
    int has[ROMFS_MODS_MAX];   // per mod: 1 a manifest, 0 none, -1 a bad one
    double o[ROMFS_MODS_MAX][2];
    uint32_t cell[ROMFS_MODS_MAX], w[ROMFS_MODS_MAX], h[ROMFS_MODS_MAX];
    int top = -1;
    for (int i = 0; i < n; i++) {
        has[i] = manifest(dir, ids[i], o[i], &cell[i], &w[i], &h[i], folders[i], sizeof folders[i]);
        if (has[i] == 1 && top < 0) top = i;   // the highest mod with a manifest
    }
    if (top < 0) return NULL;
    Chart *c = calloc(1, sizeof *c);
    if (!c || !(c->cells = calloc((size_t)w[top] * h[top], 1))) {
        free(c);
        rt_log("far zone: no memory for a %ux%u chart", w[top], h[top]);
        return NULL;
    }
    c->x0 = o[top][0], c->z0 = o[top][1], c->cell = cell[top], c->w = w[top], c->h = h[top];
    snprintf(line, sizeof line, "chart of mod %s: %ux%u cells of %u m from (%.1f, %.1f)", ids[top], c->w, c->h, c->cell,
             c->x0, c->z0);
    say(line);
    uint64_t t0 = plat_now_ms();
    BdatInput in[ROMFS_MODS_MAX];
    Paint p[ROMFS_MODS_MAX];
    memset(in, 0, sizeof in);
    memset(p, 0, sizeof p);
    for (int i = 0; i < n; i++) {
        in[i].name = ids[i];
        if (i != top && (has[i] < 0 || (has[i] > 0 && !(o[i][0] == c->x0 && o[i][1] == c->z0 && cell[i] == c->cell &&
                                                         w[i] == c->w && h[i] == c->h)))) {
            snprintf(line, sizeof line, "mod %s: left out of the chart: its own zone/chart.json is %s", ids[i],
                     has[i] < 0 ? "not a manifest" : "not the one in use");
            say(line);
            continue;
        }
        if (!folders[i][0]) continue;
        p[i].folder = folders[i], p[i].id = ids[i];
        int err = plat_fs_list(folders[i], add_paint, &p[i]);
        if (err || p[i].oom) {   // a list it can't see whole: none of it, as a mod's paint must not be half used
            snprintf(line, sizeof line, "mod %s: left out of the chart: its chart folder %s", ids[i],
                     p[i].oom ? "has more files than memory allows" : "can't be listed");
            say(line);
            for (int k = 0; k < p[i].n; k++) {
                free((void *)p[i].v[k].stem);
                free((void *)p[i].v[k].data);
            }
            p[i].n = 0;
            continue;
        }
        in[i].json = p[i].v, in[i].njson = p[i].n;
        in[i].ids = mod_ids_of(ids[i], &in[i].nids);
    }
    int used = bdat_raster_layers(c->cells, c->w, c->h, NULL, in, n, bdat_raster_names_from_ids, in, "chart", note,
                                  NULL);
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < p[i].n; k++) {
            free((void *)p[i].v[k].stem);
            free((void *)p[i].v[k].data);
        }
        free(p[i].v);
        free((void *)in[i].ids);
    }
    size_t painted = 0, all = (size_t)c->w * c->h;
    for (size_t k = 0; k < all; k++) painted += c->cells[k] != 0;
    rt_log("far zone: chart ready, %zu of %zu cell(s) painted by %d mod(s), in %llu ms", painted, all,
           used < 0 ? 0 : used, (unsigned long long)(plat_now_ms() - t0));
    return c;
}

static Chart *current(void) {
    if (__atomic_load_n(&built, __ATOMIC_ACQUIRE)) return chart;
    plat_mutex_lock(&lock);
    if (!built) {
        chart = build();
        __atomic_store_n(&built, 1, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&lock);
    return chart;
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
    int known = v && region_known(v);
    // Each region once a boot as answered and once as not set up (a lookup before the world load set the far regions
    // up, then one after), for tests and bug reports: the lookup has many callers (missions, the minimap, the region
    // writer), so logging every change could log several lines a frame.
    uint32_t bit = 1u << (v & 31), *s = &seen[v && !known][v >> 5];
    if (!(__atomic_load_n(s, __ATOMIC_RELAXED) & bit) && !(__atomic_fetch_or(s, bit, __ATOMIC_RELAXED) & bit))
        rt_log("far zone: (%.0f, %.0f) is chart cell %.0f, %.0f: region %u%s", x, z, fc, fr, v,
               !v ? " (not painted: the game's edge cell)"
                  : known ? "" : " (not set up this boot: the game's edge cell)");
    if (!known) return 0;   // not painted, or a region the game has no slot for: the edge cell, as before
    c->x[0] = v;
    return 1;
}
