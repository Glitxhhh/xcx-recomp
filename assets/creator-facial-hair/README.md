# Pictures of the facial hair styles

The pictures for the character creator's Mustache and Beard grids when the facial hair head mod of
[tools/beard_mod.py](../../tools/beard_mod.py) is installed: one for each of its 4 mustaches and 8 beards on each of the
seven male base faces, 84 files. `face<0-6>-mustache<1-4>.png` and `face<0-6>-beard<1-8>.png` count the faces from 0 in
the creator's order and the styles as the mod numbers them. Each is a 104x104 PNG with a 256-colour palette and a
transparent background.

They are pictures of the running game, taken with this project. Nothing in them comes from the game's files: no icon,
texture or mask of the game is copied or mixed in.

## How they were shot

- A male avatar with a short hairstyle and the near black blue hair colour of the creator's male preset (facial hair
  takes the hair colour). Nothing is tinted: a style looks as the game draws it on the player.
- Standing in New Los Angeles, facing 310 degrees, clear weather, the clock at 12:00, brightness 85, with the character's
  own shadow draws hidden (they stripe the face).
- A close camera that shows the face as the game's own grid cells do. The 3D scene and the window at 3840x2160.
- The character is cut out with the depth picture of the same frame, and olive or dark green pixels left by the grass
  behind soft hair are removed.
- The cell is the area average of a crop of the shot, so nothing is enlarged.

Each face has its own camera angle and crop for mustaches and for beards, chosen so that the eyes, nose, mouth and chin
fall where the game's cells have them and every whole style stays inside the cell. A beard's strip along the jaw may
leave the cell at the left, as it does in the game's own beard cell.

## Making them again

After a change of a style, of the angle or of the light, run
[tools/creator_facial_hair_icons.py](../../tools/creator_facial_hair_icons.py); the file says what it needs. The poses,
crops and settings are in the `.json` file beside it.
