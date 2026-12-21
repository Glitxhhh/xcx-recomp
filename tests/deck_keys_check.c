// tests/deck_keys_test.py: runtime/deck_keys.c with the Deck detection stubbed.
// "layout <on_deck> [id]" prints deck_keys_desktop_layout's answer for that SteamGameId (none when left out);
// "take <on_deck>" prints two deck_keys_tip_take answers in a row, with SteamGameId from the environment.
#include <stdio.h>
#include <stdlib.h>

#include "../runtime/deck_keys.c"

static int fake_on_deck;
int cfg_on_steam_deck(void) { return fake_on_deck; }

int main(int argc, char **argv) {
    if (argc >= 3 && !strcmp(argv[1], "layout")) {
        printf("layout %d\n", deck_keys_desktop_layout(atoi(argv[2]), argc >= 4 ? argv[3] : NULL));
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "take")) {
        fake_on_deck = atoi(argv[2]);
        int first = deck_keys_tip_take();
        int second = deck_keys_tip_take();
        printf("take %d %d\n", first, second);
        return 0;
    }
    fprintf(stderr, "usage: deck_keys_check layout <on_deck> [id] | take <on_deck>\n");
    return 2;
}
