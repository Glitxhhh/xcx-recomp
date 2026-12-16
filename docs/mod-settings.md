# Settings pages for mods

A mod can give players a settings page in F1 > Mods: switches, sliders and lists, each with a description, grouped in
sections, in the menu's language. A game-file mod declares its page in its `mod.json`; a Lua mod registers the same
page from Lua (`host.settings.register`, [lua-mods.md](lua-mods.md)). Both are checked by the same rules, the values
are kept in the same file, and the Mods tab draws them the same way.

A game-file mod's page sits under its On box in the library. While the mod is off, the page stays visible but greyed,
with "Turn <mod> on to change these"; its values are kept.

## A page in mod.json

```json
{
  "id": "classic-ending",
  "settings": {
    "version": 2, "id": "options", "title": "Classic ending",
    "description": "How the story ends after chapter 12.",
    "sections": [
      {"id": "story", "title": "Story", "fields": [
        {"id": "al", "type": "enum", "default": "meets", "label": "Al",
         "description": "Whether Al joins the story.",
         "options": [
           {"id": "meets", "label": "Meets you after chapter 12", "description": "As on the Wii U."},
           {"id": "absent", "label": "Not in the game"}]},
        {"id": "scene", "type": "bool", "default": true, "label": "Wii U ending scene",
         "shown_when": "al=meets", "applies": "next-start"}
      ]}
    ],
    "text": {
      "ru": {"title": "Классическая концовка", "al": "Ал", "al.desc": "Присоединится ли Ал к сюжету."},
      "zh-Hans": {"al": "阿尔"}
    }
  }
}
```

### The page

| Key | |
|---|---|
| `version` | `2` (or `1`, below). A build that reads only older versions refuses a newer page with "needs a newer build". |
| `id` | the page's id. |
| `title` | its title, shown above the rows. |
| `description` | optional: a line under the title. |
| `fields` or `sections` | the rows: a list of fields, or 1 to 4 sections, each with `id`, `title`, optional `description` and its own `fields`. A page holds 8 fields at most, sections included. |
| `text` | optional: translations, below. |
| `actions` | Lua pages only (buttons with a handler, [lua-mods.md](lua-mods.md)); a version 2 page in `mod.json` refuses it, version 1 ignores it. |

### Fields

| Key | |
|---|---|
| `id`, `label` | the field's id and its label. |
| `type` | `bool` (a switch, `default` true or false), `integer` (a slider: `min`, `max`, `default`, whole numbers within ±1,000,000) or `enum` (a list: 2 to 8 `options`, each with `id`, `label` and an optional `description`; `default` is an option id). |
| `description` | optional: a greyed line under the row, also its tooltip. An enum shows the chosen option's description too. |
| `applies` | optional: `live` (the default) or `next-start`. A next-start field says "Applies at the next start of the game" under its row, and the mod reads the value the page had when the game started until the next start. |
| `shown_when` | optional: `"<field>=<option>"` or `"<field>=true"` / `"=false"`, naming an earlier enum or bool field. The row shows only while that field holds that value: for choices that only mean something under another one. Its value is kept while it is hidden. |

Ids are lower case letters first, then letters, digits, `_`, `-` or `.`, at most 64 bytes; a version 2 page's ids
have no `.`, which joins the keys of its texts (below). `title` and `desc` are kept
for the page's own texts, so no field, option or section may use them. Field ids are unique on the page and differ
from the section ids. Labels and titles are one line of UTF-8 text of at most 96 bytes; descriptions at most 400 bytes.

### Translations

`text` maps a language code (as the menu's: `ru`, `zh-Hans`, ...) to that language's texts, by key:

| Key | Text |
|---|---|
| `title`, `desc` | the page's title and description |
| `<field>`, `<field>.desc` | a field's label and description |
| `<field>.<option>`, `<field>.<option>.desc` | an option's label and description |
| `<section>`, `<section>.desc` | a section's title and description |

A text missing in the menu's language shows in English. Translated labels may be 192 bytes, descriptions 800 bytes
(Cyrillic and Chinese letters take two or three bytes each). English is the page itself, never a `text` entry.

### Version 2 refuses what it doesn't know

A version 2 page with a key this build doesn't know is refused whole, with the key and where it is ("sections[0].
fields[1]: unknown key "colour""), so that an older build never shows a page whose meaning it would get wrong. Keys
starting with `x-` are free for the author's own notes, anywhere on the page. A refused page shows its reason in red
in the Mods tab and in the log; the mod itself still loads, and `@setting:` options of it are not given.

Version 1 pages (the Lua format since the first Lua mods) stay accepted, in `mod.json` too: they have no descriptions,
sections, translations, `applies` or `shown_when`, and they ignore keys they don't know.

A mod whose page matters can require the capability `settings-pages` (`"requires": ["settings-pages"]`,
`docs/mod-state.md`, "Mods that need a capability"): a build older than settings pages in `mod.json` then
leaves the mod out and says so, instead of running it without its page.

## Where the values go

Values are kept per install, beside `xcx.exe` in `mod-settings/<mod folder>.ini`, as Lua mods' have always been
([lua-mods.md](lua-mods.md), "Settings interface v1"). They don't travel with a save. A value that no longer fits the page
is handled as for Lua mods: a field no longer on the page is ignored, an option chosen by its id survives reordering,
but a value the page no longer allows (a range narrowed, an option removed) sets the stored file aside, and the page
starts from its defaults with a note under it.

### Feeding a feature: `@setting:` in options

A mod passes a value to a built-in feature through `options` (`docs/mod-flag-answers.md`, "Options
for features"). In place of a number, an option can name a field of the mod's own page:

```json
"features": ["example.extra-rules"],
"options": {"example.extra-rules": {"pace": "@setting:pace", "brisk": "@setting:pace=brisk", "caps": "@setting:caps"}}
```

- `"@setting:<field>"`: a bool's 0 or 1, an integer's value, an enum's option index (0 for the first).
- `"@setting:<field>=<option>"`: 1 while an enum field holds that option, else 0 (for a bool, `=true` or `=false`).
- The feature reads the value each time it asks (`mod_state_option`), so a live field reaches it as soon as the
  player changes it, and the feature decides when it asks again. A next-start field gives the value the game started
  with.
- An option naming a field the page doesn't have (or a page that is refused) is not given: the feature keeps its
  default, and the log says why once.
- `@setting:` reads the `mod.json` page only, never a page a Lua mod registers.

### Conditions that follow a setting: `@setting:` in flags

A data mod's tables can ask the page too. A flag declared with `"answer": "@setting:<field>"` or
`"@setting:<field>=<option>"` (`docs/mod-flag-answers.md`) is answered from the page at every test of
it: the same values as an option above, read when the game asks. The game's conditions (`FLD_ConditionList_Flag`,
checked through `FLD_GameCondition`) test their flags at every check, so a condition on such a flag follows the
player's choice at its next check, without a restart.

```json
"requires": ["setting-flags"],
"flags": [{ "name": "al-meets", "type": 1, "answer": "@setting:al=meets" }],
"settings": { "version": 2, "id": "options", "title": "Classic ending", "fields": [
  { "id": "al", "type": "enum", "default": "meets", "label": "Al",
    "options": [{ "id": "meets", "label": "Meets you after chapter 12" }, { "id": "absent", "label": "Not in the game" }] } ] }
```

In a table, write the same text in the flag's cell: `"@setting:al=meets"` is the number of the flag declared with that
answer, the same as `"@flag:al-meets"` (`docs/mod-ids.md`, "Names in place of numbers"):

```json
{ "patch": true, "rows": [
  { "$name": "flag/al-offer", "<AA0F6D4E>": 1, "<9A0D5941>": "@setting:al=meets", "<F3FAE174>": 1 } ] }
```

- The flag must be declared: a cell `"@setting:..."` that no flag of the mod's `mod.json` answers leaves its table out,
  and the merge's line says which flag to declare. The answer is at most 63 bytes, so the field id (with `=<option>`)
  is at most 54.
- The condition row names the flag by its type and number: its type column (`<AA0F6D4E>` above) must be the flag's
  `type`, its flag column (`<9A0D5941>`) holds the `@setting:` text, and `<F3FAE174>` is the lowest value that holds.
  The flag reads the field's value whole, not cut to the bits of its `type`; a value below 0 reads as a large number.
- A set of such a flag (an event script setting it) changes nothing and is never stored: the page answers.
- A field or option the page doesn't have (or a page that is refused, or a mod whose page can't be read) reads 0, with
  one log line per answer text.
- A next-start field (`"applies": "next-start"`) answers the value the game started with.
- `setting-flags` in `requires` keeps the mod off a build that doesn't answer flags this way: it would read 0 there.

**Offer conditions only.** A setting can change mid-play, so a condition on it can turn false while the player is in
the middle of what it allowed. Use it where the game decides whether to offer or show something (the condition of a
mission's offer, an NPC's appearance before the player talks to them, a list entry), never on a condition the game
checks again later to keep a mission, a step or a scene going. Where one row is both (the game checks the offer
condition again while the mission runs), write it as "the setting, or already taken": two condition rows, one on the
setting and one on the flag the mission sets when taken, so turning the setting off stops new offers and leaves taken
ones alone. A list the game builds once and keeps (a mission board while it is open) shows a change the next time the
game builds it. A check made while the player changes the setting may read some rows before the change and some after
(a slider passes through each value as it moves); the next check reads them all anew.

### A Lua mod with a mod.json page

A Lua package whose folder also has a `mod.json` page uses that page: `host.settings.register` is then refused ("this
mod's settings come from its mod.json"), and `host.settings.get` reads the page's values. In this version such a mod
gets no `settings.changed` event; it reads the value when it needs it.

The `settings-pages` capability can't keep a Lua mod off an older build: Lua packages don't read `mod.json`'s
`requires`. On a build without version 2, `host.settings.register{version=2}` fails the mod's start with "unsupported
settings schema version", and `host.settings.get` finds no field for a `mod.json` page.

## Limits

Up to 64 game-file mods with pages in their mod.json (past that, the page is refused with that reason), and every
Lua mod that runs (16 at most) may have one. Per page: 8 fields, 4 sections, 8 options per enum, 8 languages in
`text`, 4096 JSON values in all. A `mod.json` is read up to 1 MB and 32 levels deep (a Lua table: 8 levels); a
`mod.json` without `settings` is never refused for its size or for JSON this reader can't follow.

## For runtime code

| File | What it holds |
|---|---|
| `runtime/mod_page.c` | the validator for both sources (`mod_page_read`), the reader of `mod.json`'s page (`mod_page_from_json`), and the page texts by mod (`mod_ui_text`) |
| `runtime/mod_data_pages.c` | game-file mods' pages: read on first use, read again when the Mods tab shows the mod and its `mod.json` changed; `mod_data_page_value` gives `@setting:` options and Lua's `host.settings.get` their values |
| `runtime/mod_runtime.c` | Lua's `host.settings.register`: version 1 as before, version 2 through `mod_page_read` |
| `runtime/ui/mods_page.cpp` | `settings_rows`, the one drawing of a page for both |
