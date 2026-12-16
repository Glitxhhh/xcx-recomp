// Battle spoils at Streamlined: the list of what a fight gave, in place of the game's window (battle_spoils.c,
// spoils_list.h). A title with the counts, under it a reel of up to three rows that steps through the loot one line at
// a time under a cyan plate: a bar in the rarity's color, the name, the count, and at the right a chip on a key item or
// an Intergalactic, or the credits for copies sold (over 99). It fades in and out where it stands and takes no input.
// Its words are the game's own in the game's language, its numbers in the game's numeral font, and each name has the
// item's category icon from the game's icon sheet, as the game's window shows them (both read from the player's game
// files once Battle spoils is Streamlined; ui/game_font.cpp). An overlay because, with the window gone, the game has
// no screen of its own that lists what a fight gave. At Original nothing is read or loaded here.
#include "ui/spoils_panel.h"
#include "ui/game_font.h"
#include "imgui_internal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "ov.h"
#include "platform/platform.h"
#include "spoils_list.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int rt_battle_spoils_on(void);
void gfx_fit_rect(int cw, int ch, int dw, int dh, int out[4]);
}

static uint32_t g_font_gen;   // rt_spoils_list_glyphs as of the atlas
static ImFont *g_numerals;    // the game's numeral font in the atlas, NULL when it couldn't be read

// The game's numerals and icons are read once Battle spoils is Streamlined: at Original nothing is read or loaded.
static bool g_font_on, g_icons;   // the atlas has the numerals; the icon sheet is up
static VkPhysicalDevice g_phys;
static VkDevice g_dev;
static VkQueue g_queue;
static uint32_t g_family;

bool spoils_panel_font_old(void) {
    return g_font_gen != rt_spoils_list_glyphs(NULL) || (rt_battle_spoils_on() && (!g_font_on || (g_dev && !g_icons)));
}
bool spoils_panel_live(void) { return rt_spoils_list_live(); }

// The overlay's own font for what it has (the French oe), then the language's system font.
static void names_font(ImFontAtlas *fa, float px, const void *latin, int latin_size);

void spoils_panel_font(ImFontAtlas *fa, float px, const void *latin, int latin_size, const ImWchar *ranges) {
    names_font(fa, px, latin, latin_size);
    g_font_on = rt_battle_spoils_on();
    g_numerals = g_font_on ? game_font_add(fa, px, latin, latin_size, ranges) : NULL;
    if (g_numerals) {
        fa->Build();
        game_font_bake(fa);   // the game's glyphs into the alpha pixels before the upload converts them
    }
    if (g_font_on && g_dev && !g_icons) g_icons = true, game_icons_up(g_phys, g_dev, g_queue, g_family);
}

// Only kept here: the icons go up with the font made once Battle spoils is Streamlined (spoils_panel_font).
void spoils_panel_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family) {
    g_phys = phys, g_dev = dev, g_queue = q, g_family = queue_family, g_icons = false;
    if (rt_battle_spoils_on()) g_icons = true, game_icons_up(phys, dev, q, queue_family);
}

void spoils_panel_down(VkDevice dev) {
    if (g_icons) game_icons_down(dev);
    g_icons = false, g_dev = VK_NULL_HANDLE;
}

static void names_font(ImFontAtlas *fa, float px, const void *latin, int latin_size) {
    static uint32_t bits[SPOILS_GLYPH_WORDS];
    g_font_gen = rt_spoils_list_glyphs(bits);
    if (!g_font_gen) return;
    static ImVector<ImWchar> ranges;   // read by the atlas until it is built
    ImFontGlyphRangesBuilder b;
    int n = 0;
    for (int c = 0x100; c < 0x10000; c++)
        if (bits[c / 32] >> c % 32 & 1) b.AddChar((ImWchar)c), n++;
    ranges.clear();
    b.BuildRanges(&ranges);
    ImFontConfig lc;
    lc.MergeMode = true;
    lc.FontDataOwnedByAtlas = false;
    fa->AddFontFromMemoryTTF((void *)latin, latin_size, px, &lc, ranges.Data);
    const char *code = ov_language();
    const bool hans = !strcmp(code, "zh-Hans") || !strcmp(code, "zh-CN");
    const char *lang = !strncmp(code, "ko", 2) ? "ko" : strncmp(code, "zh", 2) ? "ja" : hans ? "zh-Hans" : "zh-Hant";
    char path[512];
    uint64_t size = 0;
    uint8_t *data = plat_font_path(lang, path, sizeof path) ? (uint8_t *)plat_file_read(path, &size) : NULL;
    if (data && size > 100) {   // ImGui rejects font data this small
        ImFontConfig sc;
        sc.MergeMode = true;
        sc.FontDataOwnedByAtlas = true;   // freed with the atlas's input data
        fa->AddFontFromMemoryTTF(data, (int)size, px, &sc, ranges.Data);
    } else {
        free(data);
        data = NULL;
    }
    rt_log("battle spoils: %d characters of the game's names asked of %s", n, data ? path : "our font only: no system font");
}

// A word of the panel: the game's own (spoils_list.h), English when the game's isn't there or the font can't show it.
static const char *word(ImFont *f, int w) {
    static const char *const english[SPOILS_WORDS] = {"Battle Spoils", "Items", "Sold", "Important Items", "Important Item",
                                                      "Intergalactic"};
    const char *s = rt_spoils_list_word(w);
    for (const char *p = s; *p;) {
        unsigned ch;
        p += ImTextCharFromUtf8(&ch, p, NULL);
        if (ch >= 0x80 && !f->FindGlyphNoFallback((ImWchar)ch)) return english[w];
    }
    return *s ? s : english[w];
}

static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float ease(float x) { x = 1 - clamp01(x); return 1 - x * x * x; }

void spoils_panel_draw(int width, int height, bool behind) {
    enum { MAXL = SPOILS_SHOWN };
    static RtSpoilsLine L[MAXL];
    RtSpoilsView v;
    if (!rt_spoils_list_view(&v, L, MAXL) || v.lines <= 0) return;
    const int nl = v.lines < MAXL ? v.lines : MAXL;
    const float t = v.t_ms / 1000.0f, in = v.in_ms / 1000.0f, out = v.out_ms / 1000.0f, len = v.len_ms / 1000.0f,
                hold = v.hold_ms / 1000.0f;
    float a = clamp01(t < in ? t / in : t > len - out ? (len - t) / out : 1);

    // the reel: each line's own time, the first one's after a hold; the focus moves onto a line at the start of its
    // time
    float tt = fminf(fmaxf(t - in - hold, 0), len - in - hold - out), start = 0;
    int k = 0;
    while (k + 1 < nl && tt >= start + L[k].ms / 1000.0f) start += L[k++].ms / 1000.0f;
    const float p = k ? k - 1 + ease((tt - start) / fminf(0.28f, 0.35f * L[k].ms / 1000.0f)) : 0;
    const int rows = nl < 3 ? nl : 3;
    // the focus sits in the middle row, but near the ends in the top or bottom one, so no row is ever empty
    float top = fmaxf(0, fminf(p - (rows - 1) * 0.5f, (float)(nl - rows)));
    // loot that joins gives the reel new lines to move to: it slides there, and comes back up if it was fading out
    static struct { int batch; uint32_t t; float a, off, slide; } was;
    const bool going = was.batch && v.t_ms >= was.t;   // the same list as at the last picture
    const float dt = going ? (v.t_ms - was.t) / 1000.0f : 0;
    if (going) a = fminf(a, was.a + dt / in);
    was.slide = !going ? 0 : was.batch != v.batch ? top - p - was.off : was.slide * expf(-dt * 10);
    top = fmaxf(0, top - was.slide);
    was.batch = v.batch, was.t = v.t_ms, was.a = a, was.off = top - p;
    a *= v.there;

    // 848 wide in 1080p pixels, the bottom edge at 896, 48 a row under a head of 54
    int fit[4];
    gfx_fit_rect(16, 9, width, height, fit);
    const float s = fit[3] / 1080.0f, px = s < 1 ? 1 : s;
    const float x0 = roundf(fit[0] + 0.5f * fit[2] - 424 * s), x1 = x0 + 848 * s;
    const float y1 = roundf(fit[1] + 896 * s), ry = y1 - (rows * 48 + 8) * s, y0 = ry - 54 * s;
    ImDrawList *dl = behind ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    ImFont *f = ImGui::GetFont(), *nf = g_numerals ? g_numerals : f;
    auto C = [&](ImU32 c, float al) { return (c & ~IM_COL32_A_MASK) | (ImU32)(255 * clamp01(al * a)) << IM_COL32_A_SHIFT; };
    // text with its middle at y, from x on or (right) up to it; returns its width
    auto text_in = [&](ImFont *ff, float x, float y, float size, ImU32 c, float al, const char *str, bool right) {
        const ImVec2 z = ff->CalcTextSizeA(size * s, FLT_MAX, 0, str);
        const ImVec2 at(right ? x - z.x : x, y - z.y * 0.5f);
        dl->AddText(ff, size * s, ImVec2(at.x + px, at.y + px), C(IM_COL32_BLACK, al * 0.6f), str);
        dl->AddText(ff, size * s, at, C(c, al), str);
        return z.x;
    };
    auto text = [&](float x, float y, float size, ImU32 c, float al, const char *str, bool right) {
        return text_in(f, x, y, size, c, al, str, right);
    };
    auto number = [&](float x, float y, float size, ImU32 c, float al, const char *str, bool right) {
        return text_in(nf, x, y, size, c, al, str, right);
    };
    const ImU32 white = IM_COL32(226, 236, 246, 255), label = IM_COL32(150, 232, 240, 255), line = IM_COL32(150, 176, 200, 255),
                gold = IM_COL32(252, 198, 50, 255), credits = IM_COL32(255, 228, 160, 255);
    // Common, Rare, Unique, Prime, Intergalactic, as the game's window colors them
    static const ImU32 rarity[5] = {IM_COL32(142, 145, 150, 255), IM_COL32(70, 168, 233, 255), IM_COL32(172, 151, 42, 255),
                                    IM_COL32(218, 92, 227, 255), IM_COL32(225, 120, 72, 255)};

    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), C(IM_COL32(10, 14, 20, 255), 0.72f));
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + 2 * px), C(line, 0.8f));
    dl->AddRectFilled(ImVec2(x0 + 16 * s, ry - 4 * s), ImVec2(x1 - 16 * s, ry - 4 * s + px), C(line, 0.35f));

    // the title and the counts, from the right: Items n, Sold n +credits, Important Items n
    const float hy = y0 + 27 * s, tw = text(x0 + 20 * s, hy, 26, white, 1, word(f, SPOILS_TITLE), false);
    char val[3][40];
    const char *lab[3];
    int n = 0;
    lab[n] = word(f, SPOILS_ITEMS), snprintf(val[n++], sizeof val[0], "%u", v.items);
    if (v.sold) lab[n] = word(f, SPOILS_SOLD), snprintf(val[n++], sizeof val[0], "%u \xC2\xB7 +%u", v.sold, v.sold_credits);
    if (v.keys) lab[n] = word(f, SPOILS_KEYS), snprintf(val[n++], sizeof val[0], "%u", v.keys);
    float wide = 0;
    for (int i = 0; i < n; i++)
        wide += f->CalcTextSizeA(22 * s, FLT_MAX, 0, lab[i]).x + nf->CalcTextSizeA(24 * s, FLT_MAX, 0, val[i]).x + 36 * s;
    // too wide in some languages: the sold copies go, each line of them says so too
    if (n == 3 && wide > x1 - x0 - tw - 44 * s) lab[1] = lab[2], memcpy(val[1], val[2], sizeof val[1]), n--;
    float x = x1 - 20 * s;
    for (int i = n - 1; i >= 0; i--) {
        x -= number(x, hy, 24, white, 1, val[i], true) + 8 * s;
        x -= text(x, hy, 22, label, 1, lab[i], true) + 28 * s;
    }

    // the plate under the line in focus, then the lines
    const float fy = ry + (p - top) * 48 * s;
    dl->AddRectFilled(ImVec2(x0 + 12 * s, fy + 2 * s), ImVec2(x1 - 12 * s, fy + 46 * s), C(IM_COL32(20, 112, 122, 255), 0.85f));
    dl->PushClipRect(ImVec2(x0, ry), ImVec2(x1, ry + rows * 48 * s), true);
    for (int i = 0; i < nl; i++) {
        const float off = fmaxf(fmaxf(top - i, i - (top + rows - 1)), 0);   // how far past the window's ends
        if (off >= 1) continue;
        const RtSpoilsLine &l = L[i];
        const float al = (fabsf(i - p) < 0.5f ? 1.0f : 0.62f) * (1 - off), y = ry + (i - top + 0.5f) * 48 * s;
        const ImU32 rc = rarity[(l.rarity < 1 ? 1 : l.rarity > 5 ? 5 : l.rarity) - 1];
        dl->AddRectFilled(ImVec2(x0 + 24 * s, y - 15 * s), ImVec2(x0 + 32 * s, y + 15 * s), C(rc, al));
        float tx = x0 + 44 * s;   // the icon (the sheet's 36 x 36 cell at 30 px, white like the game's), then the name
        if (game_icon_draw(dl, GAME_SHEET_ITEMS, l.icon, ImVec2(tx, y - 15 * s), ImVec2(tx + 30 * s, y + 15 * s),
                           C(white, al)))
            tx += 40 * s;
        const float nw = text(tx, y, 25, white, al, l.name, false);
        char b[48];
        const unsigned kept = l.count - (l.sold < l.count ? l.sold : l.count);
        if (kept > 1) snprintf(b, sizeof b, "\xC3\x97%u", kept), number(tx + 16 * s + nw, y, 25, white, al, b, false);
        const float rx = x1 - 24 * s;
        if (l.key || (l.rarity >= 5 && !l.sold)) {   // the chip
            const char *w = word(f, l.key ? SPOILS_KEY : SPOILS_LEGENDARY);
            const ImVec2 z = f->CalcTextSizeA(19 * s, FLT_MAX, 0, w), p0(rx - z.x - 20 * s, y - 14 * s);
            dl->AddRectFilled(p0, ImVec2(rx, y + 14 * s), C(IM_COL32(20, 16, 12, 255), al * 0.8f));
            dl->AddRect(p0, ImVec2(rx, y + 14 * s), C(l.key ? gold : rc, al), 0, 0, px);
            text(rx - 10 * s, y, 19, l.key ? gold : rc, al, w, true);
        } else if (l.sold) {
            snprintf(b, sizeof b, "+%u", l.credits);
            const float cw = number(rx, y, 22, credits, al, b, true);
            snprintf(b, sizeof b, "%s %u", word(f, SPOILS_SOLD), l.sold);
            text(rx - cw - 14 * s, y, 20, IM_COL32(237, 160, 159, 255), al, b, true);
        }
    }
    dl->PopClipRect();
}
