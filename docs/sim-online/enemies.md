# The owner's enemies

In a co-op room the creator owns the world ([session.md](session.md), "the owner"), and that includes its enemies:
every game shows the owner's enemies, in the owner's places, moving as the owner's game moves them. This page is about
how they get to the other games. Hits, deaths and rewards across games are a later step. Code:
`runtime/coop_enemies.c`, called from `runtime/coop_game.c`.

## What the game does in a mission

An online mission's enemies are network objects of type 4 that belong to the host.

- **The spawn.** A placement's spawn, main+0x384c60(&level, bank, ordinal, enemy, &place, scale, network, flag, yaw),
  takes the network path when its argument `network` is set and a session is up (main+0x45e710). On the host the
  interface makes the object (main+0x443de8, with the map, the placement, the enemy, the place, the turn, the scale,
  the level and the body's generation), the body factory builds the body with a network part (main+0xfd4b4), and the
  body holds the object at +0x1c8. With `network` set and the controller's byte +0x10e8 clear it makes no enemy at all
  (main+0x384d78).
- **The update.** The online controller updates each object of the host's (main+0x43af2c), which sends what changed.
  It does that itself only in a mission (the controller's byte +0x10e9), as for the players' objects
  ([players.md](players.md)).
- **The copies.** The other games read the objects. The step after a read (main+0x43b77c, from main+0x3b00d8) leaves an
  enemy's object as it is; a mission's other games build a copy of each with the game's builder main+0x124360 from a
  short description (id, generation, enemy, scale, level), which enters the copy in the list of remote enemies. That
  list has 64 places and takes the next one from a free stack whose count it does not check (main+0x37dfec).

In the open world every placement calls the spawn with `network` 0 (main+0x384aa0 takes it from the placement's row),
so each game makes its own enemies, and two games roll the same placement differently: one placement gave three of one
enemy on one game and five of another on the other.

## What co-op does

The owner's enemies are the shared ones; a game that joined shows copies of them and none of its own.

- **On the owner's game.** While the session is up, a placement's spawn (the call from main+0x384bac) gets `network`
  set, unless the controller's byte +0x10e8 is clear, so the game makes the enemy the way a mission's host does. The
  enemies that stood before the session were spawned locally: the owner gives each its object afterwards, the one
  nearest its player first, one per update, with the same call the network spawn makes (main+0x443de8) and the network
  part the network spawn's body gets. That call needs the placement each body came from and its enemy and scale, which
  only the spawn knows, so from the start of the game, while the co-op add-on is on, the local spawns of placements
  are noted: the body factory (main+0xfcc90, called from main+0x384ea8) is told the enemy and the scale, the
  placement's set-up of the body (main+0x384f70, called from main+0x384bcc) the body and its placement. Each update the
  owner runs the objects' own update (main+0x43af2c). Like a player's object, the object posts an event when its state
  differs from the last one it posted, which only a mission's controller takes; that word (+0x1788) is written first,
  so no event is posted.
- **On a game that joined.** While the session is up its placements spawn nothing: a placement's spawning update
  (main+0x383e40, which main+0x382aa8 calls once the placement's spawn timer has run out) does not run. That update
  takes the next waiting spawn off the placement's list (+0x178, count +0x1cc) before it spawns, so a spawn answered
  with no enemy would lose it, and the placement would not make that enemy again after the session (seen in the game:
  the joiner's own enemies stayed away after it left). Held at the entry, as the update's own early returns hold it,
  the timer stays run out and the waiting spawns stay on the list. The enemies its own placements made before it joined go, once, with the game's own retirement request
  (main+0x1ef7e0). For each of the owner's enemies whose object it has read (the step after a read, main+0x43b77c) it
  builds a copy with the game's builder (main+0x124360), once the object holds the owner's values (its keys at +0x58
  and its HP at +0x260/+0x264 have arrived, and the object is not removed), and only while the list of remote enemies
  has a free place. The copy's handle is the last node of that list. At most four are built in one update.
- **When the owner removes an enemy**, the session removes its object on every game, and the copy goes with it: the
  game's own removal. A copy that goes while this game's player stays is not built again; one that went with a change
  of scene (a travel, a reset) is built again.
- **At the end.** On the owner's game each enemy keeps its body as a local one: its object is let go
  (main+0x43b0f0, main+0xbae8b0, while the session still holds it), its network part is removed (main+0x1ed5c4) and
  the body no longer holds it, as for a player ([players.md](players.md)). On a game that joined the copies are retired
  with the game's own request, and its placements' updates run again and spawn its own enemies.

### The action pool (10a)

What one game's actors do in a fight reaches the others as records of category 2: a hit (`0x20506`: target, source,
control word), attacks and Arts, battle counters (subtype 5) and a death (`0x2e`, then `0x2f` with its records, then
`0x33`). The game queues them per station (main+0x4568d0) and the controller's update (main+0x45fd50) hands the
batches to the pool's publisher (main+0x457900: main+0x456e50 per station, then the reliable ones by main+0x45d694)
only while the controller's byte +0x10e9 is set, as in a mission; otherwise main+0x4579b0 discards them
(main+0x457240). A hook at that function's entry (`rt_coop_record_publish`, runtime/coop_players.c) calls the
publisher instead while a session of the add-on runs. The byte stays clear, so nothing else of a mission runs, and
category 1 still never leaves (main+0x4568d0, [players.md](players.md)). The receiving game takes the records at
main+0x44139c, each case finding its actor (main+0x1f57d0) and dropping a record whose actor it does not have.

In the game (`r10a2`, the owner standing idle, the joiner attacking a shared enemy, a temporary readout of the owner's
enemy objects' HP at +0x264): the joiner's hit showed 99 on the enemy's tail, and the owner's enemy went from 61605
to 61507 HP. No other enemy of the owner's lost HP. The joiner's battle then ended within a few seconds: the owner's
game releases an enemy whose own side is not in the battle (main+0x4c3a8), which the engagement of 10c changes.

More runs on `scirpos-accepted`, each with temporary readouts (a copy's HP at +0x264 on the joiner, the calls asking
whether a defeated enemy gives experience and class points, and character record 0's experience +0x7c and class word
+0x2f6, as main+0x34a8c0 returns it):

| Run | Who fights | Joiner | Owner |
|---|---|---|---|
| `r10a4`, `r10a5` | both | the copy's HP follows the owner's enemy down to 0; the experience and class point calls once; its own Battle Spoils window | the same calls once; Battle Spoils |
| `r10a6` | the owner, the joiner stands by | sees the fight (damage numbers, Arts) and the copy dies; no reward call | the reward calls once |
| `r10a7` | both, then the joiner saves from its menu | experience 4753 to 4760, class word +1; the save written | the same values |
| `r10a8` | the joiner loads that save | experience 4760 and the class word as saved | its fresh copy of the save: 4753 |

Each game pays its own player from its own death handler and writes it to its own save: the copy's death record makes
the joiner's handler run, and a game that took no part in the fight gets nothing, the original's rule for a mission.
The items in the Battle Spoils window were taken but not checked in the save. A kill by the joiner alone is in the
next section.

### Who fights an enemy (10c)

An enemy's AI keeps a list of the actors it is in battle with (AI +0x158: rows at +0x10, their count at +0xb0, at most
20). Each row counts on its actor's battle counter (+0x2c0), and the game's combat manager calls a game in battle while
that counter is not 0. Where the AI takes up a fight it adds the actor that attacked (main+0x52050(list, actor, kind 2,
propagate 1), called at main+0x4cd0c), and the propagation (main+0x524dc) adds the attacker's party. While the online
session is up the propagation leaves this game's own player out, because in a mission every player's game adds its own.
Here only the owner's game has the enemy. When only a joiner fights it, the owner's list has no player of the owner's,
the owner is not in the battle, and in world mode 0 the game releases the enemy within seconds (main+0x4c3a8, run
`r10a2`).

On the owner, a hook at main+0x52050's entry (`rt_coop_enemy_engage`, runtime/coop_enemies.c) lets the call from
main+0x4cd0c run, then adds the owner's player to the same list with kind 2 and no propagation, as the propagation does
offline. The game's append skips a handle that is there and a full list. Every other caller of main+0x52050, and every
joined game, gets the game's own call. The earlier split-screen mod did the same on the owner (its V237, played). The
joiner needs nothing of its own: the owner's records give the joiner's player its row on the copy, and the copy's death
clears it.

In the game (`scirpos-accepted`, the owner standing, in `r10c2` 80 m away, the joiner attacking alone;
a temporary readout every second of this game's player's battle counter and of character record 0's experience +0x7c and
class word +0x2f6):

| Run | Joiner | Owner |
|---|---|---|
| `r10c1` | its enemy keeps fighting; after 2 minutes half its HP is gone; counter 1 | counter 1; the owner stood beside the fight and died of the enemy's attacks |
| `r10c2` | kills the enemy alone: counter 1, then 0; experience 4753 to 4759, class word +1; its Battle Spoils window, then the field out of battle | counter 1, then 0; experience +6, class word +1; its Battle Spoils window |

The step added the owner's row once per fight; the game called main+0x52050 from main+0x4cd0c 58 times in `r10c2`.

**Known limits.** The owner is in every fight a joiner takes up, wherever it stands (80 m away in `r10c2`): it shares
the kill, as offline a party member who stood by does, and the enemy can attack it, as in `r10c1`. The battle counter is
left as the game keeps it; it returned to 0 on both games in every run, and the unit test checks that the owner's row
counts once however often the enemy takes the fight up, and that the counter is 0 once the dead enemy's list is cleared.
A Skell's row (the owner riding) comes with step 11.

**A world that goes down.** A joiner's battle counter changes only by the owner's records: the joined game never adds
a row itself, and each of its counter changes comes from the record reader (the call at main+0x441550 of
main+0x1f0a30, unpublished); the owner's game makes them with main+0x1f0a30 published, from its append (main+0x521c8)
and its row release (main+0x527ac). The game adds the change without a test (main+0x1f0a54) and counts a battle while
the counter is not 0. A world that goes down on either game parts the two counts:

- **The owner's** (a game over, a fast travel, a map jump): its world reset takes the bodies down, and the copy of the
  joiner's player goes before the enemies' lists are cleared; the release skips a row whose handle no longer resolves
  (main+0x52770), so its counter change is never made or sent. The joiner then stayed in battle, with its battle view
  on a far enemy: after a game over in runs `r10d1`, `r10d4`, `r10d6` (counter 1 to the end, 129 to 204 s; `r10d9`
  traced it: the owner's companion took up a fight, the propagation added the joiner's copy with kind 4, and at the
  game over that list's four releases changed no counter of the copy), after the owner's warp of 600 m in `r10db`.
  The owner's enemies are all gone then, and with them every row of the joiner's player, so the owner counts each time
  its world goes down in its `WORLD` message ([world.md](world.md)), and on a change the joined game takes the count
  left away with the same call the records make (main+0x1f0a30(player, 0x20, -count, unpublished)), once its player
  stands in the world.
- **The joiner's** (its own travel): the game builds its player's character again with the counter at 0, while the
  owner's rows that counted on the old one stay until the owner's enemies let them go; their release then took the new
  one to -1, kept to the end (`r10dc`, `r10df`). The joined game keeps the count the old character had as rows that are
  not the new one's, and leaves out as many releases of the records (main+0x1f0a30's delta made 0 at its entry, for the
  call at main+0x441550 on this game's player only); a release that would take the counter below 0 is left out too,
  since on a joined game it can only be for a row whose +1 went to a character or a world that is gone. The owner's
  world going down forgets those rows as well.

Runs with the warp made once the player is in battle (a temporary plan line): `r10dg`, the owner warps 600 m: the
joiner logged `left the owner's battles: the owner's world went down (1)` and its counter stayed 0 to the end; `r10dh`,
the joiner warps: `built again in 1 of the owner's battles`, the owner's release then `counts 0`, the counter 0 to the
end; `r10dj`, the owner's game over: `the owner's world went down (1)` before the travel to the owner's restart, the counter
0 after it, and the next fight counted 1 and 0 again.

### A copy defeated (10d)

The death handler (main+0x1a4204, event 0x2f) tells the game "this enemy was defeated" (main+0xef690(enemy data id, 0,
0), the call at main+0x1a4264). The quest manager's kill receiver (main+0xd5c74) and the squad and segment receivers
hear of a kill only from that call. The online mission's trackers among them (main+0x16faa8, through main+0x1715ec)
send their new count as a record of category 1 (type 0x26, main+0x456bd8), which a session does not queue
(`rt_coop_record_queue`), so a joiner's count stays on its own game and the owner cannot count it again (followed
through the four receivers of slot +0x128 in the review of #714). For a network copy (actor +0xd0 bit 6) the handler
skips the call (main+0x1a424c), because in a mission the copy's own game, the host's, makes it. A joiner's enemies are
all copies of the owner's, so its quests never counted a kill. The handler then gives this game its rewards only if it
was in the battle: the enemy's battle flags (+0xb6, bit 5) and the combat manager's participation (the object at
main+0x1d55678, +0x2e8).

On a joined game, right after the call that follows the skip (main+0x1a426c, which both ways reach), a copy that passes
those two tests is told defeated with the same call and arguments, once (`rt_coop_enemy_defeated`, runtime/
coop_enemies.c). A game that did not fight gets neither the rewards nor the count, as in a mission. The owner's own
enemies are not copies, and its handler makes the call itself. The earlier split-screen mod made the same call for a
copy (its V251) and counted and completed a kill mission on both games.

In the game (`scirpos-accepted`, the mission "Squashing Scirpos", five native scirpos, enemy 4032, counted in 8-bit
flag 386; `XCX_DEV_STATE_TRACE=1` logs the flag store's changes, and a temporary readout logged each call of the kill
receiver):

| Run | Joiner | Owner |
|---|---|---|
| `r10d2` | in three kills: the receiver called for each (4032, 4025, 4032); flag 386 0 to 1 to 2 | four kills; flag 386 0 to 1 to 2 |

The owner's fourth kill was its own: the joiner was not in the battle, and got no call, no count and no reward.

### A fight before the rest of step 10

Battle starts, deaths and rewards across games are the rest of step 10. Until then a fight is each game's own, apart
from the hits above:

- **The owner's enemies on the owner** are its own bodies: the network spawn gives them an object, they are not copies.
  Its kill runs the game's death handler as offline, with experience and spoils through the answers of 4b
  ([provider.md](provider.md)); a tyrant it kills goes through the same handler (not shown). In the game (`fk1`) the
  owner fought one of its shared enemies beside the joiner, and the fight ran and ended as offline; its result window
  was not captured. 4b's runs showed a kill in a session paying 125 base experience and its spoils.
- **Quests.** The quest manager asks main+0xcff68 before it counts a kill and before its update looks at the running
  quests, and that asks the game's session test (main+0x45e710), which says yes while a room lasts, as in a mission,
  where quests are the mission's. Since 4b the answer table says no to that caller (return address main+0xcff80,
  [provider.md](provider.md)), so each game's quest manager works on its own save during a room as offline (run
  `r10d2`: the owner's count of an accepted kill mission rose at its kills). A joiner's quests hear of the kills of
  copies through 10d (below).
- **A joiner and the owner's enemies.** A joiner's hits reach the owner's enemy (10a), and with 10c the owner's game
  keeps the enemy in the fight and a joiner's kill rewards both (above); before 10c the owner's game released the enemy
  within seconds. Before 10a nothing reached it: in the game (`fk2`) the joiner fought a copy for 85 s, its TP rising,
  while the copy's HP bar stayed full and the owner's game showed no fight. With 10d a joiner's kill counts for its
  quests; whether a tyrant the joiner kills is marked defeated in its save is not shown.
- **Joining during a fight.** The main menu, where the Online screen is, does not open in a battle (+ opens the battle's
  item list, `fk1`), and `coop_start` joins when a save loads, so a game joins out of battle and retires no enemy it is
  fighting. Not shown: an owner in a battle when a game joins.

### The game's own checks

| Check | Why it is here |
|---|---|
| a placement's update is held only when its caller is main+0x382aac, on a game that joined, while the session is up | the owner's placements and every game outside a session spawn as before |
| the spawn's caller is main+0x384bac and its `network` is 0 | only a placement's own spawn changes; a scripted one (the call from main+0x385358) is the story's, and step 9b |
| the controller's byte +0x10e8 is 1 before `network` is set | with it clear the game makes no enemy at all (main+0x384d78) |
| a body gets an object only while it stands, lives, has no object, no network part, is not remote and is not being removed | the network spawn makes the object for a body that has none |
| the object the call made is an enemy object, its generation is the body's, it is this game's, its enemy is the body's | the body holds only what the call made for it |
| a copy is built only while the list's free count is above 0 | the list takes the next place without a check (main+0x37dfec) |
| a copy is built only once its object holds the owner's values | the builder takes the enemy, scale and level from the object |

## What is tested

`tests/coop_game_check.c`, `enemies()`, with the game's calls answered by a stand-in:

- the owner: no change without a session; the nearer of two enemies first, with the call's arguments (map, placement,
  enemy, scale, level, generation, place); a body the spawn did not note gets no object; each object updated once a step
  with its state posted first; a placement's spawn gets `network`, another caller's does not, and none while the byte is
  clear; a network spawn's enemy is updated; a removed object is not; at the end the enemies keep their bodies and lose
  their objects and parts;
- a placement's update runs without a session and on the owner's game;
- a joining game: its own enemy goes; its placement's update is held, another caller's is not, and its spawn is not
  changed; after the end the update runs again; objects of the
  owner's are built once each after their values arrived, its own objects and another caller's reads are not; a copy
  that went is built again only in a new world; none while the list is full; a removed object is not built; at the end
  the copies are retired.

In the game (two games on one computer, 640x360, the owner from a save in Noctilum, the joiner from a save in New Los
Angeles, 2026-12-18): the owner gave objects to its 56 enemies; the joiner travelled to it and built 56 copies, and
every 10 s the same 35 to 47 of them had moved the same 670 to 950 m on both games; no id twice. The owner warped 650 m
away: it spawned 33 enemies the network way, the joiner built 33 copies, and both then showed the same 20. A second
joiner, after the first left, built all 56 again. A joiner from the owner's own save at the owner's place retired its
27 own enemies and built the owner's 58; the pictures show the same enemies in the same places on both games, with no
second set.

The ends, with the game running on (each game left the room as the details screen's Leave does, by a temporary plan
line): the joiner left first and retired its 57 copies; its placements then spawned 57 enemies of its own at once, and
its picture shows the same three enemies beside it as before it joined. The owner left later: its 55 to 57 enemies kept
their bodies, alive, with no object and no network part, and went on moving (38 to 47 of them each time); later both
games spawned the same new enemies as evening came, and the owner's daytime ones went, on both. Then the owner's player
targeted the nearest of them and fought it: the enemy took damage and hit back (pictures). Before the hold of the
placement's update, the joiner's own enemies did not come back after it left: only ten spawned in 85 s, all of them
the evening's new ones. With the final code (no plan line), the owner's game quit, which ended the room for the
joiner: it retired its 57 copies, and its picture 50 s later shows its own three enemies beside it again.

Not shown in the game: whether a copy plays its walking and other animations (its place follows the owner's; the
pictures did not show one up close), and more than 64 of the owner's enemies near a joining game.
