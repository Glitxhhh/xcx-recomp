// Release notes in the menu: the subset of Markdown GitHub release bodies and our changelog use, drawn with ImGui's
// draw list. The update window (ui/update_ui.cpp) shows the release bodies with it.
//
// Understood: headings (# to ######: a level-1 or level-2 heading as a section name in label cyan, capitals in the
// Game look; deeper ones as a bold line), bullets ("- ", "* ", "+ ", indented once more for a sub-bullet), numbered
// items ("1. "), **bold** and __bold__, `code` (shown as its text), [links](url) (the text only: nothing in the notes
// opens a link), <!-- comments --> and other HTML tags (dropped), blank lines between paragraphs, "---" rules (a gap).
// Anything else shows as plain text. Text wraps at word ends; a run with no space (Chinese, a long URL) is cut between
// characters.
#pragma once

#include "imgui.h"

struct NotesMdLook {
    ImFont *font;          // the text font (ImGui's current font when NULL)
    float size;            // the text size in pixels
    float scale;           // the menu's scale (gaps and the bullet's indent)
    ImU32 text;            // body text
    ImU32 strong;          // **bold** and level-3+ headings: drawn twice, a pixel apart, in this color
    ImU32 section;         // level-1 and level-2 headings
    bool caps;             // section names in capitals (the Game look, after the game's group names)
};

// Draws md with its top left at `at`, wrapped to width; dl NULL only measures. Returns the height it takes.
float notes_md_draw(ImDrawList *dl, const char *md, ImVec2 at, float width, const NotesMdLook &look);
