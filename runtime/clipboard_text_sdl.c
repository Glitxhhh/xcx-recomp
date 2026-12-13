// The text of the system clipboard for the in-game menu's own text entry (clipboard_text.h).
#include "clipboard_text.h"

#include <stddef.h>

#include "platform/platform.h"

// The length of s without a character the cut left in two at its end. A lead byte says how long its character is; a
// character that is not all there, or a lone continuation byte, goes.
static size_t whole_characters(const unsigned char *s, size_t n) {
    size_t i = n;
    while (i > 0 && (s[i - 1] & 0xc0) == 0x80) i--;   // back to the lead byte of the last character
    if (i == 0) return 0;                              // continuation bytes only
    unsigned char lead = s[i - 1];
    size_t len = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
    return i - 1 + len > n ? i - 1 : n;
}

const char *clipboard_text_get(void) {
    static char text[CLIPBOARD_TEXT_MAX];   // the pointer ImGui keeps stays valid until the next call
    size_t n = plat_clipboard_get(text, sizeof text);
    if (n >= sizeof text) n = sizeof text - 1;   // a platform that did not stop at the size
    text[whole_characters((const unsigned char *)text, n)] = 0;
    return text;
}

void clipboard_text_set(const char *utf8) {
    if (utf8) plat_clipboard_set(utf8);
}
