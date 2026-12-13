// The text of the system clipboard for the in-game menu's own text entry (Dear ImGui's Platform_GetClipboardTextFn and
// Platform_SetClipboardTextFn, installed in ui/menu.cpp on Linux). The frame thread calls it, one at a time.
#pragma once

#define CLIPBOARD_TEXT_MAX 4096   // bytes of a paste, with the NUL; the longest entry (swkbd.h KB_LIMIT) is 1500 bytes

// The clipboard's text, valid until the next call of this function. "" when there is none or it could not be read in
// time (platform.h plat_clipboard_get); at most CLIPBOARD_TEXT_MAX - 1 bytes, cut after a whole character.
const char *clipboard_text_get(void);
// Puts utf8 on the clipboard (platform.h plat_clipboard_set).
void clipboard_text_set(const char *utf8);
