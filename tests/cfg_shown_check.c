// cfg_each_shown, the settings "Copy system info" lists (runtime/sysinfo.c): the co-op room's secret, its addresses and
// its start setting are "(set)", from xcx.ini and from the environment alike, and no value of theirs is in the text;
// every other setting keeps its value. A line of xcx.ini without '=' is named in the log by its number alone, since it
// may be a private setting's. Built against runtime/cfg.c (-DCFG_C="path") by tests/cfg_shown_test.py, which
// sets the XCX_ variables this program expects.
#include CFG_C

#include <stdarg.h>

static const char *INI = "coop_secret = SECRET77\n"
                         "COOP_ADDRESS = 198.51.100.23:5000, 203.0.113.9\n"
                         "coop_start = \"JOINCODE\"\n"
                         "coop_network = 1\n"
                         "coop_secret LINESECRET\n";
static const char *PRIVATE[] = {"SECRET77", "198.51.100.23", "203.0.113.9", "JOINCODE",
                                "ENVSECRET", "192.0.2.44", "ENVSTART",   // the values the environment sets, too
                                "LINESECRET"};

static char logged[4096];
void rt_log(const char *fmt, ...) {
    va_list ap;
    size_t n = strlen(logged);
    va_start(ap, fmt);
    vsnprintf(logged + n, sizeof logged - n, fmt, ap);
    va_end(ap);
}
void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(2);
}
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
int plat_setenv(const char *name, const char *value) { (void)name, (void)value; return 0; }
int plat_file_exists(const char *path) { (void)path; return 1; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    (void)path;
    *size = strlen(INI);
    return (uint8_t *)strdup(INI);
}
int plat_file_write_atomic(const char *path, const void *data, size_t n) { (void)path, (void)data, (void)n; return 0; }
int64_t plat_file_size(const char *path) { (void)path; return (int64_t)strlen(INI); }
int plat_exe_path(char *out, size_t cap) { (void)out, (void)cap; return 0; }

static char text[8192];
static size_t at;

// The line sysinfo.c's put_setting writes for each setting.
static void line(const char *key, const char *value, int from_env, void *ctx) {
    (void)ctx;
    at += (size_t)snprintf(text + at, sizeof text - at, from_env ? "  XCX_%s=%s (environment)\n" : "  %s = %s\n", key,
                           value);
}

static int failures;
#define CHECK(ok, ...) ((ok) ? 0 : (failures++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), printf("\n")))

int main(void) {
    CHECK(cfg_load("xcx.ini"), "xcx.ini was not read");
    cfg_each_shown(line, NULL);
    const char *want[] = {"  COOP_SECRET = (set)\n", "  COOP_ADDRESS = (set)\n", "  COOP_START = (set)\n",
                          "  COOP_NETWORK = 1\n", "  XCX_COOP_SECRET=(set) (environment)\n",
                          "  XCX_COOP_ADDRESS=(set) (environment)\n", "  XCX_COOP_START=(set) (environment)\n",
                          "  XCX_COOP_NETWORK=1 (environment)\n"};
    for (size_t i = 0; i < sizeof want / sizeof *want; i++) CHECK(strstr(text, want[i]), "no '%.*s' in:\n%s",
                                                                  (int)strlen(want[i]) - 1, want[i], text);
    for (size_t i = 0; i < sizeof PRIVATE / sizeof *PRIVATE; i++)
        CHECK(!strstr(text, PRIVATE[i]), "'%s' is in the text:\n%s", PRIVATE[i], text);

    CHECK(strstr(logged, "line 5"), "the log doesn't name the line without '=': '%s'", logged);
    for (size_t i = 0; i < sizeof PRIVATE / sizeof *PRIVATE; i++)
        CHECK(!strstr(logged, PRIVATE[i]), "'%s' is in the log: '%s'", PRIVATE[i], logged);

    // an empty value says it is empty, not that it is set
    at = 0, text[0] = 0;
    line("COOP_SECRET", "", 1, NULL);
    size_t empty = at;
    at = 0, text[0] = 0;
    shown("COOP_SECRET", "", 1, &(Shown){line, NULL});
    CHECK(at == empty && !strstr(text, "(set)"), "an empty secret: '%s'", text);
    // a key in lower case is matched too
    at = 0, text[0] = 0;
    shown("coop_address", "192.0.2.1", 0, &(Shown){line, NULL});
    CHECK(strstr(text, "(set)") && !strstr(text, "192.0.2.1"), "a lower-case key: '%s'", text);

    printf("cfg_shown_check: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}
