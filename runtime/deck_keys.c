// The Desktop Layout tip for the Steam Deck (deck_keys.h).
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "deck_keys.h"

int deck_keys_desktop_layout(int on_deck, const char *steam_game_id) {
    if (!on_deck) return 0;
    return !steam_game_id || !steam_game_id[0] || !strcmp(steam_game_id, "0");
}

static int deck_keys_taken;   // the tip was asked for in this run (only the SDL event thread asks)

int deck_keys_tip_take(void) {
    if (deck_keys_taken) return 0;
    deck_keys_taken = 1;
    return deck_keys_desktop_layout(cfg_on_steam_deck(), getenv("SteamGameId"));
}
