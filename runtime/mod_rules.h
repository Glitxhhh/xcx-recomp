// Mod rules (runtime/mod_rules.c): the "logic" part of a mod's mod.json, compiled at load into a small program with
// no loops and run in C on the mod events (mod_events.h). The cheapest way a mod adds logic: a rule costs about as much
// as a function call, so rules may run on the game's own threads. What needs more (a loop over a list, a temporary,
// state richer than numbers) is a script's job.
//
//   "logic": {
//     "values":  { "kind": {}, "chain": {}, "kills": {"keep": "save", "max": 9999} },
//     "texts":   { "badge": {"en": "Hunter badge: {n} kills", "ja": "..."} },
//     "rules": [
//       {"on": "enemy.defeated", "if": ["chain > 0", "kind == event.kind"], "do": ["add chain 1"],
//        "else": ["set kind event.kind", "set chain 1"]},
//       {"on": "enemy.defeated", "if": ["chain == 10"], "do": ["add kills 1", "toast badge kills"]},
//       {"on": ["party.wiped", "fast.traveled", "zone.moved", "city.entered"], "do": ["set chain 0"]}
//     ]
//   }
//
// Values are u32 from 0, adding and taking away stop at 0 and at "max" (default 4294967295). A value lives until the
// next save load, or with "keep": "save" in the save's mod state (docs/mod-state.md) under its name. Conditions: `A op B`
// (== != < <= > >=), a bare operand (not 0), `not <condition>`, `chance N` (N in 100). Operands: a number, a value,
// event.<field>, flag:<name> (a flag the mod declares). Actions: set/add/sub <value> <operand> (done at once: later
// rules see them), flag <name> <operand>, give <type> <id> <count>, toast <text> [operand] ({n} in the text) (asked for
// at once with their operands as they are then, done at the frame's safe point). Every rule of an event runs, in file
// order: "do" when all its conditions hold, else "else". Actions never run rules in the same evaluation.
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_RULES_MAX = 64, MOD_RULE_CONDS = 8, MOD_RULE_ACTS = 8, MOD_RULES_VALUES = 32, MOD_RULES_TEXTS = 16,
       MOD_RULES_FLAGS = 16, MOD_RULES_MODS = 32 };

// Every present (runtime/boot.c, before mod_events_update): reads the "logic" of each enabled mod again when the enabled
// mods change. A mod whose logic text is unchanged keeps its values; a mod turned off takes its rules with it; a logic
// with a mistake is left out whole, with the reason in the log and a line under the mod's row in the F1 Mods tab.
void mod_rules_update(void);
// A value of an owner's rules now; 0 when not found (found tells). Any thread (host.value, runtime/mod_game.c).
uint32_t mod_rules_value(const char *owner, const char *name, int *found);

#ifdef __cplusplus
}
#endif
