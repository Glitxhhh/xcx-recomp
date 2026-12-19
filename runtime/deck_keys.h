// A tip for Steam Deck players whose buttons reach the game as keyboard keys (#571). Steam's Desktop Layout, which
// applies to a program started outside Steam in Desktop Mode, sends Esc for B. Esc opens the F1 menu
// (ui/menu_sdl.cpp, menu_sdl_event) and is unbound in the game's own key layout, so every B toggles our menu and the
// game never gets a back press. The tip says to start the game from Steam with a gamepad layout. Only the SDL window
// (ui/menu_sdl.cpp) asks: the Windows build does not run on the Deck (docs/steam-deck.md).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// 1 when the keys of a Deck most likely come from Steam's Desktop Layout: the game runs on a Steam Deck (on_deck) and
// Steam did not start it (steam_game_id is NULL, empty or "0"; Steam sets SteamGameId for its own games and for
// non-Steam shortcuts alike).
int deck_keys_desktop_layout(int on_deck, const char *steam_game_id);

// Called on an Esc press that opens the F1 menu: 1 the first time in a run that the state above holds, then 0. The
// caller shows the tip once (ui/menu.cpp, menu_deck_keys_tip).
int deck_keys_tip_take(void);

#ifdef __cplusplus
}
#endif
