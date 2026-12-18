// Sea of a map mod's own (docs/map-mods.md, "Sea"): the game's sea is one flat mesh of the map's environment model that
// ends about 21.5 km from the middle of the map. A sea line of a map mod names a rectangle, and the overlay
// (runtime/map_overlay.c) adds it to that mesh while the game runs, so the game draws it as its own sea. The chunk
// comes from the player's own map data; the mod ships four numbers.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define MAP_SEA_MIN_SIDE 100.0f      // a rectangle's side (m)
#define MAP_SEA_MAX_SIDE 100000.0f
#define MAP_SEA_MAX_AT 200000.0f     // and its corners, from the middle of the map
#define MAP_SEA_CELL 2000.0f         // its grid's cells, at most (the game's own triangles are up to 6.6 km)
#define MAP_SEA_MAX_VERTS 0xffffu    // the mesh's vertices with every rectangle's (the game's indices are u16)

typedef struct { float x0, z0, x1, z1; } MapSea;   // x0 < x1, z0 < z1

// Whether r is a rectangle a sea line may name: every number in range.
int map_sea_ok(const MapSea *r);

// Why map_sea_add left a rectangle out (its left[k]), and the words for it.
enum { MAP_SEA_MADE, MAP_SEA_OVER_GAME, MAP_SEA_OVER_OTHER, MAP_SEA_FULL };
const char *map_sea_left_why(int code);

// Adds the nr rectangles to the sea mesh of environment model chunk src (n bytes, unpacked): *out, the chunk with the
// sea surface's vertex and index buffers copied with the rectangles' grids after the game's own vertices and triangles
// (kept byte for byte), everything else as it is. A rectangle that overlaps the game's sea or an earlier one that is
// made, or doesn't fit the mesh, is left out (left[k]). 1 done (*out malloc'd, also when every rectangle is left out),
// 0 a chunk this build doesn't read (why), -1 out of memory.
int map_sea_add(const uint8_t *src, size_t n, const MapSea *r, int nr, uint8_t *left, uint8_t **out, size_t *out_n,
                char *why, size_t why_cap);
