// What the Lua host (mod_runtime.c) reaches of the game, all through copies (runtime/mod_game.c): the game events a
// package listens for ("game.enemy.defeated" in its events table, api=2) and actions it asks for (host.action.*). The
// Lua host's tests stub this file (tests/mods).
//
// The game's threads never wait for Lua: an event is copied into a bounded queue (dropped and counted when it is full)
// and the mod worker is woken only if it can be without waiting.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_GAME_KINDS = 16, MOD_GAME_FIELDS = 4, MOD_GAME_OWNERS = 64 };   // owners: at least the Lua host's MOD_LIMIT

typedef struct {
    int kind;                      // mod_game_kind of name
    char name[24];                 // "enemy.defeated"
    int n;                         // fields
    char field[MOD_GAME_FIELDS][8];
    uint32_t value[MOD_GAME_FIELDS];
    uint64_t fired_ns;             // kern_now_ns when it fired (0 in the Lua host's tests)
} ModGameEvent;

int mod_game_kind(const char *name);   // an event's kind (1 ..< MOD_GAME_KINDS) by its name without "game."; 0 none
void mod_game_want(int kind);          // a package listens for it: queue it from now on
int mod_game_take(ModGameEvent *out);  // the mod worker: the oldest queued event; 0 when none
void mod_game_set_wake(void (*wake)(void));   // mods.c: wakes the worker without waiting (NULL: none)
uint32_t mod_game_loads(void);   // bumped at each save load (mod_state_save_loads; not a change of mods): a package stopped in a game event comes back
void mod_game_delivered(const ModGameEvent *e);   // the mod worker, after its handlers ran: with XCX_MOD_EVENTS_TEST=log,
                                                  // logs how long after it fired

// For a package (owner = its id). 1 done or queued; 0 refused (logged by the runtime).
int mod_game_flag(const char *owner, const char *name, uint32_t value);
int mod_game_give(const char *owner, uint32_t type, uint32_t id, uint32_t count);
int mod_game_toast(const char *owner, const char *text);

// A package's own flag, read back (host.flag). 1 with *value set; 0 when it declares no such flag (or the mod is off).
// A flag set by host.action.flag reads its new value from the frame it is applied.
int mod_game_flag_get(const char *owner, const char *name, uint32_t *value);
// A value of the package's own rules (its mod.json "logic", runtime/mod_rules.h), read back (host.value). 1 with
// *value set; 0 when its rules have no such value (or none loaded).
int mod_game_value_get(const char *owner, const char *name, uint32_t *value);

// Whether a package described by mod.json is let in as a data mod (romfs_mods_unmet: its requires, game_versions, all
// or nothing). A mod left out hears no game event and gets no action taken, as its data is left out. Remembered until the mods change (romfs_mods_generation).
int mod_game_let_in(const char *owner);

#ifdef __cplusplus
}
#endif
