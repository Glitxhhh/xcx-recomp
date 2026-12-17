// A mod's own sea, added to the game's: see map_sea.h. tools/map_pieces.py sea_add builds the same bytes.
//
// The map has one environment model (the header's t12 table, one entry): the sky's bodies and the sea. Its chunk, as
// read here, in u32 words: 0 the model header, 3 the vertex data, 4 the size of the block that starts there (vertex
// data, then shaders), 6 the shaders. The textures follow the block, at offsets from its end. The model header and the
// vertex data are laid out as a prop group's (the tops of map_place.c and map_ground.c).
//
// The sea's surface is the one mesh whose vertices are all at one height, with a uv of about (x / 3, z / 3) and every
// other attribute the same: it is found by that, not by its number. Its two buffers are copied with the new grids at
// their end, and put just before the shaders, which move up by whole 4 KB steps with everything after them. (Buffers at
// the chunk's end drew nothing, and ones after the shaders crashed the game; why is not traced.) A second layer lies 35
// m under the surface; it is left alone: the surface drew nothing in a test that grew both (not traced either), and
// needs no layer under it.
// The model's boxes stay the game's: the game draws this model from anywhere on the map.
#include "map_sea.h"

#include <math.h>
#include <stdio.h>

#include "map_chunk.h"

#define SEA_ATTRS 5
#define SEA_STRIDE 32u
#define STEP 4096u
// Limits on the game's chunk, which a mod may have replaced, well past the game's own (13 meshes, 2,958 sea indices).
#define SCAN_MAX (1u << 22)      // vertices read to tell which mesh is the sea's surface
#define GAME_INDICES 0xffffu     // the surface's indices
#define FLAT_SLACK 0.01f // its heights are the same to within this (the game's: 0.0001)
#define UV_SLACK 32.0f   // and its uvs, up to 7200, are x / 3 and z / 3 (the game's: to within 15.5)

// The surface's vertex: attribute type and size, in order.
static const uint16_t sea_attrs[SEA_ATTRS][2] = {{0, 12}, {5, 8}, {17, 4}, {28, 4}, {29, 4}};

#define FAIL(...)                              \
    do {                                       \
        snprintf(why, why_cap, __VA_ARGS__);   \
        return 0;                              \
    } while (0)

int map_sea_ok(const MapSea *r) {
    const float at[4] = {r->x0, r->z0, r->x1, r->z1};
    for (int k = 0; k < 4; k++)
        if (!(fabsf(at[k]) <= MAP_SEA_MAX_AT)) return 0;
    const double w = (double)r->x1 - r->x0, h = (double)r->z1 - r->z0;
    return w >= MAP_SEA_MIN_SIDE && w <= MAP_SEA_MAX_SIDE && h >= MAP_SEA_MIN_SIDE && h <= MAP_SEA_MAX_SIDE;
}

const char *map_sea_left_why(int code) {
    switch (code) {
    case MAP_SEA_OVER_GAME: return "it overlaps the game's own sea";
    case MAP_SEA_OVER_OTHER: return "it overlaps the sea of a line before it";
    case MAP_SEA_FULL: return "the sea has no room for it";
    }
    return "";
}

static int overlap(const MapSea *a, const MapSea *b) {   // sharing an edge is no overlap
    return a->x0 < b->x1 && b->x0 < a->x1 && a->z0 < b->z1 && b->z0 < a->z1;
}

// The grid lines of a side: cells of at most MAP_SEA_CELL.
static uint32_t lines_of(float lo, float hi) { return (uint32_t)ceil(((double)hi - lo) / MAP_SEA_CELL) + 1; }
static float line_at(float lo, float hi, uint32_t k, uint32_t n) {
    return k + 1 == n ? hi : (float)(lo + ((double)hi - lo) * k / (n - 1));
}

// The sea's surface in the chunk: where its buffers' records and bytes are.
typedef struct { uint64_t vrec, irec, v, i; uint32_t nv, ni; } Surface;

static double cross2(const float *a, const float *b, double x, double z) {   // which side of a -> b the point is on
    return ((double)b[0] - a[0]) * (z - a[1]) - ((double)b[1] - a[1]) * (x - a[0]);
}

// Whether r covers some of the triangle with corners t (x, z): no side of either has the other wholly beyond it.
static int covers(const MapSea *r, const float t[3][2]) {
    if (fmaxf(fmaxf(t[0][0], t[1][0]), t[2][0]) <= r->x0 || fminf(fminf(t[0][0], t[1][0]), t[2][0]) >= r->x1 ||
        fmaxf(fmaxf(t[0][1], t[1][1]), t[2][1]) <= r->z0 || fminf(fminf(t[0][1], t[1][1]), t[2][1]) >= r->z1)
        return 0;
    for (int k = 0; k < 3; k++) {
        const float *a = t[k], *b = t[(k + 1) % 3], *c = t[(k + 2) % 3];
        const double in = cross2(a, b, c[0], c[1]);
        int out = 0;
        for (int q = 0; q < 4; q++) {
            const double s = cross2(a, b, q & 1 ? r->x1 : r->x0, q & 2 ? r->z1 : r->z0);
            out += in > 0 ? s <= 0 : s >= 0;
        }
        if (in == 0 || out == 4) return 0;   // (a triangle without area covers nothing)
    }
    return 1;
}

// Whether r covers some of the game's sea. Its outline is no rectangle (an octagon), so its triangles are asked.
static int over_game(const uint8_t *src, const Surface *s, const MapSea *r) {
    for (uint32_t k = 0; k < s->ni; k += 3) {
        float t[3][2];
        for (int q = 0; q < 3; q++) {
            const uint8_t *v = src + s->v + (size_t)SEA_STRIDE * rd16(src + s->i + 2ull * (k + (uint32_t)q));
            t[q][0] = rdf(v);
            t[q][1] = rdf(v + 8);
        }
        if (covers(r, t)) return 1;
    }
    return 0;
}

// Reads vertex buffer vb of the vertex data at vd as the sea's surface: 1 when it is. All of it lies before the shaders:
// what comes after them moves. *scanned: the vertices read so far, at most SCAN_MAX.
static int surface(const uint8_t *src, uint32_t vd, uint32_t shaders, uint32_t vb, uint32_t *scanned, Surface *s) {
    uint32_t list = rd32(src + vd), count = rd32(src + vd + 4);
    uint64_t rec = (uint64_t)vd + list + 24ull * vb;
    if (vb >= count || !in(shaders, rec, 24)) return 0;
    uint32_t nv = rd32(src + rec + 4);
    uint64_t v = (uint64_t)vd + rd32(src + rec), al = (uint64_t)vd + rd32(src + rec + 12);
    if (rd32(src + rec + 8) != SEA_STRIDE || rd32(src + rec + 16) != SEA_ATTRS || nv < 3 || nv > MAP_SEA_MAX_VERTS ||
        !in(shaders, v, (uint64_t)nv * SEA_STRIDE) || !in(shaders, al, sizeof sea_attrs) ||
        memcmp(src + al, sea_attrs, sizeof sea_attrs))
        return 0;
    if ((*scanned += nv) > SCAN_MAX) return 0;
    const uint8_t *p = src + v;
    for (uint32_t k = 0; k < nv; k++) {
        const uint8_t *q = p + (size_t)SEA_STRIDE * k;
        float x = rdf(q), z = rdf(q + 8);
        if (!(fabsf(rdf(q + 4) - rdf(p + 4)) <= FLAT_SLACK) || memcmp(q + 20, p + 20, 12) || !(fabsf(x) <= MAP_SEA_MAX_AT) ||
            !(fabsf(z) <= MAP_SEA_MAX_AT) || !(fabsf(rdf(q + 12) - x / 3) <= UV_SLACK) ||
            !(fabsf(rdf(q + 16) - z / 3) <= UV_SLACK))
            return 0;
    }
    *s = (Surface){.vrec = rec, .v = v, .nv = nv};
    return 1;
}

static int find_surface(const uint8_t *src, size_t n, uint32_t *vd_at, uint32_t *shaders_at, Surface *s, char *why,
                        size_t why_cap) {
    if (n < 32) FAIL("the environment model is not a chunk this build reads");
    const uint32_t mh = rd32(src), vd = rd32(src + 12), block = rd32(src + 16), sh = rd32(src + 24);
    if (!in(n, vd, block) || sh <= vd || sh - vd > block || sh % STEP || vd % STEP || !in(sh, mh, 32) ||
        rd32(src + 4) >= sh || rd32(src + 8) >= sh)
        FAIL("the environment model is not laid out as this build knows it");
    const uint32_t models = rd32(src + mh + 24), nmodels = rd32(src + mh + 28);
    if (nmodels != 1 || !in(sh, (uint64_t)mh + models, 8))
        FAIL("the environment model holds %u models, not 1, or its list is outside the chunk", nmodels);
    const uint64_t ml = (uint64_t)mh + rd32(src + mh + models);
    const uint32_t nm = rd32(src + mh + models + 4);
    if (nm > MAX_MESHES || !in(sh, ml, 64ull * nm)) FAIL("the environment model's meshes are outside its chunk");
    uint32_t found = 0, ib = 0, vb = 0, scanned = 0;
    for (uint32_t k = 0; k < nm; k++) {
        const uint8_t *m = src + ml + 64ull * k;
        Surface t;
        const int is = surface(src, vd, sh, rd32(m + 8), &scanned, &t);
        if (scanned > SCAN_MAX) FAIL("the environment model has more meshes like the sea than this build looks through");
        if (!is) continue;
        if (rd32(m + 40)) FAIL("the game's sea is drawn in the depth pass too");
        *s = t;
        vb = rd32(m + 8);
        ib = rd32(m + 12);
        found++;
    }
    if (found != 1) FAIL("the environment model has %u meshes like the game's sea, not 1", found);
    for (uint32_t k = 0; k < nm; k++) {   // nothing else draws with its buffers
        const uint8_t *m = src + ml + 64ull * k;
        if (rd32(m + 8) != vb && (rd32(m + 12) == ib || (ib && rd32(m + 40) == ib)))   // (40: 0 for no depth pass)
            FAIL("another mesh shares the game's sea");
    }
    const uint64_t irec = (uint64_t)vd + rd32(src + vd + 8) + 12ull * ib;
    if (ib >= rd32(src + vd + 12) || !in(sh, irec, 12)) FAIL("the game's sea has no index buffer");
    s->irec = irec;
    s->i = (uint64_t)vd + rd32(src + irec);
    s->ni = rd32(src + irec + 4);
    if (s->ni > GAME_INDICES) FAIL("the game's sea has more triangles than this build reads");
    if (!s->ni || s->ni % 3 || !in(sh, s->i, 2ull * s->ni)) FAIL("the game's sea's triangles are outside its chunk");
    for (uint32_t k = 0; k < s->ni; k++)
        if (rd16(src + s->i + 2ull * k) >= s->nv) FAIL("the game's sea's triangles name vertices it doesn't have");
    *vd_at = vd;
    *shaders_at = sh;
    return 1;
}

int map_sea_add(const uint8_t *src, size_t n, const MapSea *r, int nr, uint8_t *left, uint8_t **out, size_t *out_n,
                char *why, size_t why_cap) {
    uint32_t vd, sh;
    Surface s;
    *out = NULL;
    if (!find_surface(src, n, &vd, &sh, &s, why, why_cap)) return 0;
    uint32_t nv = s.nv;
    uint64_t ni = s.ni;
    for (int k = 0; k < nr; k++) {
        left[k] = over_game(src, &s, &r[k]) ? MAP_SEA_OVER_GAME : MAP_SEA_MADE;
        for (int j = 0; j < k && !left[k]; j++)
            if (!left[j] && overlap(&r[k], &r[j])) left[k] = MAP_SEA_OVER_OTHER;
        if (left[k]) continue;
        const uint32_t nx = lines_of(r[k].x0, r[k].x1), nz = lines_of(r[k].z0, r[k].z1);
        if (nx * nz > MAP_SEA_MAX_VERTS - nv) {
            left[k] = MAP_SEA_FULL;
            continue;
        }
        nv += nx * nz;
        ni += 6ull * (nx - 1) * (nz - 1);
    }
    // the two buffers, the indices on a 64-byte step, and up to the next 4 KB
    const size_t vlen = (size_t)nv * SEA_STRIDE, iat = (vlen + 63) & ~(size_t)63;
    const size_t grown = (iat + (size_t)ni * 2 + STEP - 1) & ~(size_t)(STEP - 1);
    uint8_t *d = calloc(1, n + grown);
    if (!d) return -1;
    memcpy(d, src, sh);
    memcpy(d + sh + grown, src + sh, n - sh);
    uint8_t *v = d + sh, *i = v + iat;
    memcpy(v, src + s.v, (size_t)s.nv * SEA_STRIDE);
    memcpy(i, src + s.i, (size_t)s.ni * 2);
    uint32_t base = s.nv;
    v += (size_t)s.nv * SEA_STRIDE;
    i += (size_t)s.ni * 2;
    for (int k = 0; k < nr; k++) {
        if (left[k]) continue;
        const uint32_t nx = lines_of(r[k].x0, r[k].x1), nz = lines_of(r[k].z0, r[k].z1);
        for (uint32_t b = 0; b < nz; b++)
            for (uint32_t a = 0; a < nx; a++, v += SEA_STRIDE) {
                const float x = line_at(r[k].x0, r[k].x1, a, nx), z = line_at(r[k].z0, r[k].z1, b, nz);
                memcpy(v, src + s.v, SEA_STRIDE);   // its height and the attributes every vertex shares
                wrf(v, x);
                wrf(v + 8, z);
                wrf(v + 12, (float)((double)x / 3));
                wrf(v + 16, (float)((double)z / 3));
            }
        for (uint32_t b = 0; b + 1 < nz; b++)
            for (uint32_t a = 0; a + 1 < nx; a++, i += 12) {   // wound as the game's: seen from above
                const uint32_t p = base + b * nx + a, q = p + 1, t = p + nx, u = t + 1;
                const uint16_t tri[6] = {(uint16_t)p, (uint16_t)t, (uint16_t)u, (uint16_t)p, (uint16_t)u, (uint16_t)q};
                memcpy(i, tri, 12);
            }
        base += nx * nz;
    }
    wr32(d + s.vrec, sh - vd);
    wr32(d + s.vrec + 4, nv);
    wr32(d + s.irec, (uint32_t)(sh - vd + iat));
    wr32(d + s.irec + 4, (uint32_t)ni);
    wr32(d + 16, rd32(src + 16) + (uint32_t)grown);
    wr32(d + 24, sh + (uint32_t)grown);
    *out = d;
    *out_n = n + grown;
    return 1;
}
