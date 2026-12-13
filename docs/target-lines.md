# Target lines

In a busy fight it is hard to tell who is attacking whom. Target lines draw an arc from each fighter to the one it is
attacking, colored by side, so a crowded fight reads at a glance. The game has nothing like it; the arcs are drawn by
our overlay.

**Target lines** (the F1 menu's Game tab, **Battle** group; `target_lines` in the `[game]` section of `xcx.ini`):

| Value | What it shows |
|---|---|
| `off` (*Off*, the default) | nothing: the game as it is |
| `on_you` (*Enemies on you*) | only the enemies attacking the character you control (or your Skell) |
| `enemies` (*Only enemies*) | every enemy's arc, none of your party's |
| `all` (*All*) | every fighter's arc, your party's included |

The colors come from the game's own palette at even brightness: your party light blue (the HUD's TP blue), enemies
salmon, an enemy attacking you rose. Each arc has a soft wide stroke under a 2-pixel core (at 720 lines, scaled with the
window), a small ring at the attacker and a chevron near the target.

![Colored arcs between suids and the party fighting them.](images/target-lines-crowd.webp)
*Target lines All: suids and the party, party arcs blue, an enemy arc salmon*

![Arcs from the party members up to a giant they are fighting.](images/target-lines-giant.webp)
*Target lines All: the party on a giant*

An unknown word means Off. The setting applies at once. It needs game version 2.0.0: on another version the row stays
in the menu, grayed out with "Needs game version 2.0.0.".

## When arcs show

- Only while the character you control is in a fight, and only between fighters in that fight: an enemy that has not
  noticed you has no arc, and neither does a fighter whose target is outside the fight.
- Not in cutscenes or movies. In a fight the game's main menu cannot be opened (Plus opens the battle commands), so
  the arcs never sit over it.
- A new arc draws itself from the attacker to its target over half a second, quickly at first (most of the way in the
  first 0.2 s), with the chevron at its head. An arc that ends (a new target, a fighter down, the fight over) fades out
  over 0.15 s where it last was.

The arc rises over the two fighters instead of crossing them, so it does not hide the characters it joins: a curve from
one chest to the other through a point above the middle, a little higher the farther apart they are (at most 3.5 m
above the middle of the two ends). An end sits 1.2 m over the fighter's feet, a Skell's 4 m.

## Limits

- A big enemy's end sits at the same height as a small one's (1.2 m), so on a large enemy the arc meets its legs.
- The Skell height (4 m) is a reasoned value, not yet checked in a fight with Skells.
- A fighter that joins a fight gets its arc within a quarter second (see "How it works").
- The arcs follow the camera of the last frame drawn, one frame behind the game's own camera while it moves.

## How it works

`runtime/target_lines.c` reads the game's actor registry with plain memory reads; no game code is called and nothing is
written. Each actor keeps its current target as a handle at +0x138 and an in-fight flag in its flags at +0xb6. The
party leader comes from the party's first slot. `runtime/ui/menu.cpp` (`target_lines_draw`) projects each arc with the
scene camera of the last frame drawn (`runtime/scene_camera.c`) and draws it with the overlay, under the overlay's own
windows. The overlay's frame runs while arcs can show (the leader fights), and the camera is captured only then: the
capture starts when the leader's fight starts and stops a second after it ends.

Cost, measured on the overlay's thread in a suid fight with the whole party: drawing the arcs (the reads, the
projection and the arcs' geometry) takes about 25 microseconds a frame on average, at most about 110. The frames read
only the fighters already found; a full walk of every loaded actor (about 45 near a fight) runs every quarter second to
find new ones. A frame-time A/B in the same fight, Off and All alternated three times for 120 frames each with the frame
rate limit at 144, gave the same average frame time (6.9 to 7.0 ms) either way. Outside fights the overlay checks the
leader's fight flag each frame while the setting is on (a few memory reads). With the setting Off nothing is read and
the camera is not captured. While the camera is captured, every draw costs a call, and each draw that binds a 0x300-byte
block is compared with the frame's few candidate blocks and up to 64 blocks already turned down.
