// Battle spoils at Streamlined: the list of what was taken after a fight, drawn instead of the Battle Spoils window
// (battle_spoils.c, ui/spoils_panel.cpp).
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint32_t t_ms, len_ms, in_ms, out_ms;   // time since it began, its whole length, its fade in and out
    uint32_t hold_ms;                       // after the fade in, the first line held this long before the reel moves
    float there;                            // 1, less while it goes for the map, a menu, a load ... or comes back
    int lines, batch;   // lines (equal items as one); a number that changes when a fight's loot joins
    // all taken (with those of enemies just fallen), of them sold (over 99) and the credits for those, key items
    uint32_t items, sold, sold_credits, keys;
} RtSpoilsView;
enum { SPOILS_SHOWN = 96 };   // lines on the panel at most (the oldest go first)
typedef struct {
    char name[96];
    uint32_t count, sold, credits;          // copies taken, of them sold, credits for those
    int rarity, key;                        // 1-5; a key item
    int icon;                               // its cell in the game's item icon sheet
    uint32_t ms;                            // its time in focus (more for a key item or an Intergalactic)
} RtSpoilsLine;
int rt_spoils_list_live(void);
int rt_spoils_list_view(RtSpoilsView *v, RtSpoilsLine *l, int max);   // l: NULL, or room for max lines
// The panel's words from the game's own text, in its language; "" when the game's text isn't there
enum { SPOILS_TITLE, SPOILS_ITEMS, SPOILS_SOLD, SPOILS_KEYS, SPOILS_KEY, SPOILS_LEGENDARY, SPOILS_WORDS };
const char *rt_spoils_list_word(int w);

// The characters of the game's names that the overlay's font needs from a system font: a bit per character up to
// U+FFFF. Returns a number that goes up when there are more (0: none yet); bits may be NULL.
enum { SPOILS_GLYPH_WORDS = 0x10000 / 32 };
uint32_t rt_spoils_list_glyphs(uint32_t *bits);
#ifdef __cplusplus
}
#endif
