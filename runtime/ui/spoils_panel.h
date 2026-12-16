// The Battle spoils panel (ui/spoils_panel.cpp): what Streamlined took after a fight, low in the middle of the picture.
#pragma once
#include "imgui.h"

// The characters of the game's names the overlay's font lacks, merged into it: call after the atlas's main font (latin:
// its file), before the atlas is built.
void spoils_panel_font(ImFontAtlas *fa, float px, const void *latin, int latin_size);
bool spoils_panel_font_old(void);             // the game's names need characters the atlas was made without
bool spoils_panel_live(void);                 // a list is up, or about to be
void spoils_panel_draw(int w, int h, bool behind);   // into the picture, w x h; behind the menu while that is open
