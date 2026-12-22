// The player's avatar record in the game data object and the avatar flags of a model controller, as the field hooks read
// them (runtime/avatar_hair.c, runtime/avatar_beard.c; docs/character-creator-beards.md, "The field").
#pragma once

#define GD_PLAYER_RECORD 0xf8   // the player's avatar record in the game data object (the creator's 0x94-byte layout)
#define FIELD_READ_GAP 30       // ticks between two reads of the player's record
#define CTL_FLAGS 0x2bc         // u32 of the model controller: & AVATAR_MASK is AVATAR_MALE or AVATAR_FEMALE on an avatar
#define AVATAR_MASK 0x1c
#define AVATAR_MALE 0xc
#define AVATAR_FEMALE 0x14
