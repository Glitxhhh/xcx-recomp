// Driver for tests/map_sea_test.py: runs runtime/map_sea.c on an environment model chunk and rectangles, and writes the
// built chunk, or prints the reason it was refused.
//   map_sea_check <chunk> <out> [<x0> <z0> <x1> <z1>]...   -> "OK <left 0> <left 1> ..." or "REFUSED <why>"
#include <stdio.h>
#include <stdlib.h>

#include "map_sea.h"

int main(int argc, char **argv) {
    if (argc < 3 || (argc - 3) % 4) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    size_t n = (size_t)ftell(f), out_n;
    fseek(f, 0, SEEK_SET);
    unsigned char *src = malloc(n ? n : 1), *out;   // exactly the file's size, so a sanitizer sees a read past it
    if (!src || fread(src, 1, n, f) != n) return 2;
    fclose(f);
    int nr = (argc - 3) / 4;
    MapSea *r = calloc((size_t)nr + 1, sizeof *r);
    unsigned char *left = calloc((size_t)nr + 1, 1);
    if (!r || !left) return 2;
    for (int k = 0; k < nr; k++) {
        char **v = argv + 3 + 4 * k;
        r[k] = (MapSea){strtof(v[0], NULL), strtof(v[1], NULL), strtof(v[2], NULL), strtof(v[3], NULL)};
        if (!map_sea_ok(&r[k])) return 3;
    }
    char why[256];
    int done = map_sea_add(src, n, r, nr, left, &out, &out_n, why, sizeof why);
    if (done < 0) return 2;
    if (!done) {
        if (out) return 2;   // nothing is left for the caller to free
        printf("REFUSED %s\n", why);
    } else {
        if (!(f = fopen(argv[2], "wb")) || fwrite(out, 1, out_n, f) != out_n) return 2;
        fclose(f);
        printf("OK");
        for (int k = 0; k < nr; k++) printf(" %d", left[k]);
        printf("\n");
        free(out);
    }
    free(left);
    free(r);
    free(src);
    return 0;
}
