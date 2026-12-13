// Host check of runtime/clipboard_text_sdl.c (the clipboard text of the menu's own text entry): the paste is cut at the size
// and after a whole character, the returned string stays valid until the next call, an empty or unreadable clipboard
// gives "", a platform that reports a length past its buffer is still bounded, and a set reaches the platform. The platform is a
// fake with a clipboard buffer. Run by tests/clipboard_text_test.py. No game files.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/clipboard_text_sdl.c"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// ---- the fake platform
static const char *clip = "";          // what the system clipboard holds
static int get_fails;                  // plat_clipboard_get finds nothing (a busy window thread, no text)
static int overrun;                    // plat_clipboard_get reports a length past the buffer
static char set_text[CLIPBOARD_TEXT_MAX * 4];
static int set_calls;

size_t plat_clipboard_get(char *out, size_t cap) {
    if (!cap) return 0;
    out[0] = 0;
    if (get_fails) return 0;
    size_t n = strlen(clip), copied = n > cap - 1 ? cap - 1 : n;
    memcpy(out, clip, copied);
    out[copied] = 0;
    return overrun ? n : copied;   // overrun: says it gave all of it
}

int plat_clipboard_set(const char *utf8) {
    snprintf(set_text, sizeof set_text, "%s", utf8);
    set_calls++;
    return 1;
}

static char *repeat(char c, size_t n) {
    char *s = malloc(n + 1);
    memset(s, c, n);
    s[n] = 0;
    return s;
}

int main(void) {
    const size_t MAX = CLIPBOARD_TEXT_MAX - 1;   // the longest paste, without the NUL

    // an empty clipboard, and one that cannot be read
    clip = "";
    CHECK(strcmp(clipboard_text_get(), "") == 0);
    clip = "abc", get_fails = 1;
    CHECK(strcmp(clipboard_text_get(), "") == 0);
    get_fails = 0;

    // a join code (64 characters) and short text come through whole
    char *code = repeat('7', 64);
    clip = code;
    CHECK(strcmp(clipboard_text_get(), code) == 0);
    clip = "tr\xc3\xa8s \xe2\x82\xac \xf0\x9f\x98\x80";   // 2, 3 and 4 byte characters
    CHECK(strcmp(clipboard_text_get(), clip) == 0);

    // exactly the longest paste stays whole; longer is cut at the longest
    char *exact = repeat('a', MAX), *huge = repeat('b', 100000);
    clip = exact;
    CHECK(strlen(clipboard_text_get()) == MAX);
    clip = huge;
    const char *t = clipboard_text_get();
    CHECK(strlen(t) == MAX && t[0] == 'b' && t[MAX - 1] == 'b');

    // a character the cut would leave in two goes whole: 2, 3 and 4 byte characters, every length of the cut piece
    static const char *chars[] = {"\xc3\xa9", "\xe2\x82\xac", "\xf0\x9f\x98\x80"};
    for (int c = 0; c < 3; c++) {
        size_t len = strlen(chars[c]);
        for (size_t before = 0; before < len; before++) {   // bytes of the character that fit under the size
            size_t lead = MAX - before;                      // the characters' bytes start here
            char *s = repeat('a', lead + len + 5);
            memcpy(s + lead, chars[c], len);
            clip = s;
            t = clipboard_text_get();
            CHECK(strlen(t) == (before ? lead : MAX));       // a whole character before the size stays, a cut one goes
            if (before == 0) CHECK(strlen(t) == MAX);
            free(s);
        }
        // the character ends exactly on the size: kept
        char *s = repeat('a', MAX + 2);
        memcpy(s + MAX - len, chars[c], len);
        s[MAX] = 'z';
        s[MAX + 1] = 0;
        clip = s;
        t = clipboard_text_get();
        CHECK(strlen(t) == MAX && memcmp(t + MAX - len, chars[c], len) == 0);
        free(s);
    }

    // a platform that reports more than it was given room for is still bounded
    overrun = 1;
    clip = huge;
    t = clipboard_text_get();
    CHECK(strlen(t) == MAX);
    overrun = 0;

    // the returned string stays as it was until the next get; a set does not touch it
    clip = "first";
    const char *p = clipboard_text_get();
    char copy[16];
    snprintf(copy, sizeof copy, "%s", p);
    clipboard_text_set("put");
    CHECK(strcmp(p, copy) == 0 && strcmp(p, "first") == 0);
    clip = "second";
    const char *q = clipboard_text_get();
    CHECK(strcmp(q, "second") == 0);

    // a set reaches the platform with the text; nothing to put is ignored
    set_calls = 0;
    clipboard_text_set("hello");
    CHECK(set_calls == 1 && strcmp(set_text, "hello") == 0);
    clipboard_text_set(NULL);
    CHECK(set_calls == 1);

    free(code), free(exact), free(huge);
    if (fails) return 1;
    printf("clipboard text: all checks pass\n");
    return 0;
}
