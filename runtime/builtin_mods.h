#pragma once
// Built-in mods (runtime/builtin_mods.c, docs/builtin-mods.md): the mods shipped inside xcx.exe.

// Puts the built-in mods' files in the mods folder as this build has them; a first install turns a part on only when
// its library.ini says default = on. At start-up, before any mod is read.
void builtin_mods_install(void);
