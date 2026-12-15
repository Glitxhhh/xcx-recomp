# Built-in mods

Some mods come with XCX Recomp itself: optional changes that need code in the port as well as data, so they ship with
the build that has that code. They are game-file mods like any other: each has a row in the F1 menu's Mods tab and in
XCX Setup's Mods window, with its own switch and description. Two things set them apart:

- **They can be turned off, not removed.** Remove is grayed, since a built-in mod can't be downloaded again. Turned
  off, it changes nothing in the game.
- **Their files are the build's.** At every start the port puts each built-in mod's files in the mods folder as the
  build has them: a missing or changed file is written back, and a file under its `romfs/` the build doesn't have is
  deleted. The code a built-in mod switches on expects exactly those rows and patches. To change one, copy its folder
  under another id and change the copy.

Whether a built-in mod is on after its first install comes from its `library.ini` (`default = on` or `off`). After
that, on or off is the player's choice; a later build never changes it. A built-in mod that a later build no longer
ships is turned off and its folder deleted.

Setting: `XCX_BUILTIN_MODS=0` (environment or `xcx.ini`) leaves the mods folder alone: no built-in mod is installed or
put back. A mods folder that is a link to another place (a test instance sharing another game folder's mods) is never
written to.

## Making one

A built-in mod lives in `tools/data/builtin-mods/<id>/`:

| File | Installed as | Holds |
|---|---|---|
| `mod.json` | `mods/<id>/mod.json` | as for any game-file mod ([mod-state.md](mod-state.md)): its `features`, flags, rows |
| `library.ini` | `mods/<id>/library.ini` | name, description, `builtin = 1`, `default = on` or `off`, a group (below) |
| `files/...` | `mods/<id>/romfs/...` | tables of only some rows ([bdat-merge.md](bdat-merge.md)), file patches ([file-patches.md](file-patches.md)) |

Only our own data goes in: rows we write and file patches. Never a copy of a game file.

After adding or changing a file, run `python tools/gen_builtin_mods.py`. It writes `runtime/builtin_mods_files.inc`,
which embeds every file in xcx.exe; `tests/builtin_mods_test.py` fails while it is out of date.

`library.ini`:

```ini
name = Classic: Example
description = One or two sentences: what it changes, and that off is the game as it ships.
description.ru = The same in Russian.
description.zh-Hans = The same in Simplified Chinese.
author = XCX Recomp
builtin = 1
default = off
group = classic
group_name = Classic
part = Example
```

- **Descriptions** in the three menu languages are required for a built-in mod (the test checks). The Mods tab shows
  the one in the menu language, XCX Setup the one in its own; any mod may carry them, and a library entry's own text
  is shown before them.
- **Group**: built-in mods that belong together share a group and show as one entry in the Mods tab ("1 of 3 on")
  that opens on its parts, as a library entry with parts does ([installer.md](installer.md)). A part's `name` starts
  with the group's name and ": ", which the list leaves out under the entry.
