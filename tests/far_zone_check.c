// Command-line driver for runtime/far_zone.c, for tests/far_zone_test.py: the real file with the rest of the runtime
// stubbed out.
//   far_zone_check X,Z...   asks the world raster's lookup (main+0x18108c, a 2000 x 2000 raster) about each point
//                           and prints "X,Z region N" (the chart answered) or "X,Z game" (left to the game), then
//                           "built 0|1"
// The environment says what the stubs answer:
//   XCX_MOD_DIR      the mods folder (romfs_mods_dir)
//   XCX_TEST_MODS    the mods the game loaded, highest priority first, joined by ',' (romfs_mods_started)
//   XCX_TEST_IDS     region numbers handed out: mod:name=number, joined by ',' (mod_ids_of)
//   XCX_TEST_UNKNOWN regions this boot did not set up, joined by ',' (region_known: every other one is)
// The runtime's log lines are printed as "log <line>".
#include "../runtime/far_zone.c"

#include <stdarg.h>

const char *romfs_mods_dir(void) { return getenv("XCX_MOD_DIR"); }

int romfs_mods_started(char (*ids)[65], int cap) {
    const char *s = getenv("XCX_TEST_MODS");
    int n = 0;
    while (s && *s && n < cap) {
        const char *e = strchr(s, ',');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        snprintf(ids[n++], 65, "%.*s", (int)len, s);
        s = e ? e + 1 : NULL;
    }
    return n;
}

BdatId *mod_ids_of(const char *mod, int *n) {
    const char *s = getenv("XCX_TEST_IDS");
    BdatId *v = calloc(16, sizeof *v);
    static char names[ROMFS_MODS_MAX][16][64];   // per mod (its index in the started list), so a later call keeps them
    static int calls;
    char (*mine)[64] = names[calls++ % ROMFS_MODS_MAX];
    *n = 0;
    while (v && s && *s && *n < 16) {
        char item[200];
        const char *e = strchr(s, ',');
        snprintf(item, sizeof item, "%.*s", (int)(e ? (size_t)(e - s) : strlen(s)), s);
        s = e ? e + 1 : NULL;
        char *colon = strchr(item, ':'), *eq = strchr(item, '=');
        if (!colon || !eq || strncmp(item, mod, (size_t)(colon - item)) || strlen(mod) != (size_t)(colon - item))
            continue;
        snprintf(mine[*n], sizeof mine[0], "%.*s", (int)(eq - colon - 1), colon + 1);
        v[*n] = (BdatId){.kind = BDAT_ID_REGION, .name = mine[*n], .number = (uint32_t)atoi(eq + 1)};
        (*n)++;
    }
    if (!*n) {
        free(v);
        return NULL;
    }
    return v;
}

int region_known(uint32_t id) {
    const char *s = getenv("XCX_TEST_UNKNOWN");
    while (s && *s) {
        if ((uint32_t)atoi(s) == id) return 0;
        s = strchr(s, ',');
        s = s ? s + 1 : NULL;
    }
    return 1;
}

int rt_knob(const char *name, const char *def) {
    (void)name;
    return def && *def != '0';
}

void rt_mods_shutdown(void) {}   // platform exit's hook

void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("log ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

int main(int argc, char **argv) {
    static uint8_t cells[1];
    static uint8_t raster[24];                  // the game's raster object: cells at +8, width +16, height +20
    uint64_t cp = (uint64_t)(uintptr_t)cells;
    uint32_t side = 2000;
    memcpy(raster + 8, &cp, 8);
    memcpy(raster + 16, &side, 4);
    memcpy(raster + 20, &side, 4);
    static Cpu c;
    for (int i = 1; i < argc; i++) {
        float point[3] = {0};                   // x at +0, z at +8
        if (!strcmp(argv[i], "nan")) {
            point[0] = point[2] = NAN;
        } else if (sscanf(argv[i], "%f,%f", &point[0], &point[2]) != 2) {
            return 1;
        }
        c.x[0] = (uint64_t)(uintptr_t)raster;
        c.x[1] = (uint64_t)(uintptr_t)point;
        if (region_far_zone(&c))
            printf("%s region %llu\n", argv[i], (unsigned long long)c.x[0]);
        else
            printf("%s game\n", argv[i]);
    }
    printf("built %d\n", built);
    return 0;
}
