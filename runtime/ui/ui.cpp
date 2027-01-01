// The Dear ImGui screens of the ntr-ui library: the in-game pause menu and the achievements.
//
// The pause menu is drawn like the launcher (IE Recomp, src/styles/app.css): the same slanted
// shapes, colours, fonts and icons, measured in the launcher's CSS pixels (U() turns them into
// screen pixels). Every widget edits the .ini file, written back after each change; a binding
// is changed by pressing the new key or gamepad input.
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>  // ShadeVertsLinearColorGradientKeepAlpha, GImGui
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include <algorithm>
#include <cfloat>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <ntr/achievements.h>
#include <ntr/display_preview.h>
#include <ntr/match_stats.h>
#include <ntr/match_marker_geometry.h>
#include <ntr/native_match.h>
#include <ntr/native_page.h>
#include <ntr/native_team.h>
#include <ntr/speedrun.h>
#include <ntr/team_pitch.h>
#include <ntr/ui.h>

#include "ds_diagram.h"
#include "text_lines.h"
#include "match_plan.h"
#include "fonts_embedded.h"
#include "icons_embedded.h"
#if __has_include("../src/runtime.h")
#include "../src/runtime.h"
#include "../src/traced_letter.h"
#include "../src/window_text.h"
#include "../src/touch_pad.h"
#include "../src/android_haptic.h"
#include "../src/rumble.h"
#else  // the player's kit, where src/ is runtime/ (tools/release.py)
#include "../runtime/runtime.h"
#include "../runtime/traced_letter.h"
#include "../runtime/window_text.h"
#include "../runtime/touch_pad.h"
#include "../runtime/android_haptic.h"
#include "../runtime/rumble.h"
#endif

namespace ntr::ui {

namespace {

// ===========================================================================================
// Colours, units and fonts
// ===========================================================================================

constexpr ImU32 rgba(int r, int g, int b, float a = 1) { return IM_COL32(r, g, b, int(a * 255 + 0.5f)); }

// The launcher's palette (app.css :root and its shapes).
// kInk, kMute, kSkInk and kLine change with the high-contrast theme (set_accessibility).
ImU32 kInk = rgba(234, 241, 255);    // --ink
ImU32 kMute = rgba(159, 180, 220);   // --mute
ImU32 kSkInk = rgba(207, 224, 255);  // text of a .sk
constexpr ImU32 kCyan = rgba(58, 208, 255);    // --cyan
constexpr ImU32 kBlue = rgba(42, 107, 255);    // --blue
constexpr ImU32 kOrange = rgba(255, 122, 20);  // --orange
constexpr ImU32 kYellow = rgba(255, 211, 77);  // --yellow
constexpr ImU32 kOnLeft = rgba(31, 95, 232), kOnRight = rgba(42, 139, 255);
constexpr ImU32 kOnEdge = rgba(159, 211, 255);

// Multiplayer is green where Solo is blue: set while an online window draws itself.
bool g_online_accent = false;
constexpr ImU32 kNetLeft = rgba(22, 112, 58), kNetRight = rgba(40, 168, 88), kNetEdge = rgba(160, 240, 180);
constexpr ImU32 kNetBright = rgba(95, 211, 95);
ImU32 on_left() { return g_online_accent ? kNetLeft : kOnLeft; }
ImU32 on_right() { return g_online_accent ? kNetRight : kOnRight; }
ImU32 on_edge() { return g_online_accent ? kNetEdge : kOnEdge; }
ImU32 title_ink();  // of a group of settings, what must be seen
ImU32 accent() { return g_online_accent ? kNetBright : kCyan; }
ImU32 accent_end() { return g_online_accent ? kNetLeft : kBlue; }
struct OnlineAccent {
    OnlineAccent() { g_online_accent = true; }
    ~OnlineAccent() { g_online_accent = false; }
};
constexpr ImU32 kIconBlue = rgba(127, 183, 255);
ImU32 kLine = rgba(120, 190, 255, 0.1f);

constexpr float kSkew = 0.3249f;      // tan 18°: --skew
constexpr float kIconSkew = 0.2126f;  // tan 12°: --skew-icon

// Screen pixels per launcher CSS pixel, set for each frame of the menu.
float g_u = 1;
float U(float css) { return css * g_u; }

// [accessibility] of the settings: size of the pause menu and of the notices (0.75 to 2), and
// the high-contrast theme (opaque frame, brighter secondary text, thicker focus outline).
float g_ui_scale = 1;
bool g_high_contrast = false;

// The unit of the notices and small overlays: from the window's height, times the chosen size.
float overlay_unit(const ImGuiIO& io) { return std::clamp(io.DisplaySize.y / 520, 0.6f, 3.0f) * g_ui_scale; }

SDL_Renderer* g_renderer = nullptr;
touch::NoticeHit g_replay_notice_rect;
std::map<std::string, std::pair<std::filesystem::file_time_type, SDL_Texture*>> g_fresh_textures;
std::map<std::string, SDL_Texture*> g_png_textures;

std::filesystem::path utf8_path(const std::string& path) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()));
}

ImU32 faded(ImU32 col, float alpha) {
    const int a = int(((col >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
    return (col & ~IM_COL32_A_MASK) | (ImU32(a) << IM_COL32_A_SHIFT);
}

// Barlow Semi Condensed Medium (the default font) and Bold for text, Kanit Black Italic for
// titles (KT in the launcher), Kanit SemiBold Italic for buttons and menus (KS).
struct FontSet {
    ImFont* text = nullptr;
    ImFont* bold = nullptr;
    ImFont* heavy = nullptr;
    ImFont* label = nullptr;
};
FontSet g_fonts;

constexpr float kFontPixels = 18.0f;

// The embedded fonts (fonts_embedded.h), the same files as the launcher's, with the Japanese
// one merged into each. A system font, when one is found, is merged too for the characters
// they still do not have.
void load_fonts(float scale) {
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig embedded;
    embedded.FontDataOwnedByAtlas = false;  // the data is static
    auto from_memory = [&](const unsigned char* data, int size) {
        return io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data), size, kFontPixels * scale, &embedded);
    };
    g_fonts.text = from_memory(kTextFont, int(sizeof kTextFont));
    g_fonts.bold = from_memory(kBoldFont, int(sizeof kBoldFont));
    g_fonts.heavy = from_memory(kTitleFont, int(sizeof kTitleFont));
    g_fonts.label = from_memory(kLabelFont, int(sizeof kLabelFont));
    // Japanese (Noto Sans JP, reduced to the interface's texts) merged into each of them.
    for (ImFont* target : {g_fonts.text, g_fonts.bold, g_fonts.heavy, g_fonts.label}) {
        ImFontConfig merge = embedded;
        merge.MergeMode = true;
        merge.DstFont = target;
        io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kJapaneseFont), int(sizeof kJapaneseFont),
                                       kFontPixels * scale, &merge);
    }

    static const char* const kSystemFonts[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    const char* fallback = nullptr;
    for (const char* candidate : kSystemFonts) {
        std::error_code ec;
        if (std::filesystem::exists(candidate, ec)) {
            fallback = candidate;
            break;
        }
    }
    if (!fallback) return;
    for (ImFont* target : {g_fonts.text, g_fonts.bold, g_fonts.heavy, g_fonts.label}) {
        ImFontConfig merge;
        merge.MergeMode = true;
        merge.DstFont = target;
        io.Fonts->AddFontFromFileTTF(fallback, kFontPixels * scale, &merge);
    }
}

// ImGui sizes a font by its line height (ascender to descender), CSS by its em: for the same
// number, Kanit (line 1.495 em) and Barlow (1.2 em) come out smaller in ImGui. This is the
// ImGui size of a CSS font-size of 1.
float line_per_em(const ImFont* font) { return font == g_fonts.heavy || font == g_fonts.label ? 1.495f : 1.2f; }

struct PauseLook;                      // look.h
const PauseLook* g_look = nullptr;     // the pause menu's theme while it draws itself; nullptr: the launcher's looks
bool g_look_letters = false;           // its names are in the game's own letters

// The game's letters ([video] theme = arcade), whatever the size: whole dots.
const GameFont* (*g_game_font)(GameFace face) = nullptr;
// Calls `each` for every letter, nullptr for a space. False when the font has not all of them.
template <class Each>
bool game_letters(const GameFont& font, const char* text, const char* end, Each&& each) {
    for (const char* p = text; p != end && *p;) {
        unsigned c = 0;
        const int n = ImTextCharFromUtf8(&c, p, end);
        if (n <= 0) break;
        p += n;
        if (c == 0xA0 || c == 0x202F) c = ' ';
        if (c == 0x2019) c = '\'';
        const auto found = font.letters.find(char32_t(c));
        if (found == font.letters.end() && c != ' ') return false;
        each(found == font.letters.end() ? nullptr : &found->second);
    }
    return true;
}
float letter_dots(const GameLetter* l) { return l ? float(l->advance + 1) : 5; }
// From px, its line from py on, `d` pixels a dot; what would pass `stop` is cut.
void draw_letters(ImDrawList* dl, const GameFont& font, float px, float py, float d, ImU32 col, const char* text, const char* end, float stop) {
    game_letters(font, text, end, [&](const GameLetter* l) {
        for (int y = 0; l && y < 16 && px + float(l->width) * d <= stop; y++) {
            for (int i = 0; l->rows[y] >> i;) {
                if (!(l->rows[y] >> i & 1)) {
                    i++;
                    continue;
                }
                int n = i;
                while (n < 16 && l->rows[y] >> n & 1) n++;
                dl->AddRectFilled(ImVec2(px + float(i + l->left) * d, py + float(y) * d), ImVec2(px + float(n + l->left) * d, py + float(y + 1) * d), col);
                i = n;
            }
        }
        px += letter_dots(l) * d;
    });
}

// Text of `css` pixels (the launcher's font-size): its size (wrapped at `wrap` screen pixels
// when > 0) and drawing it.
// The launcher is read up close on a desktop; the game is often a smaller window seen from
// further away, so the small text (below 15 CSS px) is made larger, and text under 20 CSS px
// never gets smaller than about the launcher's size, however small the window. Not on a page of themes.h, where all
// is on one sheet that shrinks with the window: there the second line of a row would grow over the first.
bool g_sheet = false;
constexpr float kSheetLeast = 9;  // pixels, still read
float text_px(const ImFont* font, float css) {
    const bool body = font == g_fonts.text || font == g_fonts.bold;
    const float boost = css < 15 ? (body ? 1.15f : 1.08f) : 1.0f;
    float floor_px = css < 20 ? css * (body ? 1.08f : 0.95f) : 0.0f;  // the launcher's size, about
    if (g_sheet) floor_px = std::max(floor_px * std::min(1.0f, U(1)), kSheetLeast);
    return std::max(U(css) * boost, floor_px) * line_per_em(font);
}
// How a text is drawn: a theme of the pause menu has no slanted font, and the orange one writes its names in the game's
// letters where they are at least two pixels a dot (smaller, they are hard to read).
struct Hand {
    ImFont* font;
    const GameFont* letters = nullptr;
    float px = 0, dot = 0;
};
Hand hand_of(ImFont* font, float css, const char* text) {
    Hand h{font};
    if (g_look && (font == g_fonts.heavy || font == g_fonts.label) && !std::strstr(text, "\xE2\x86")) {  // the arrows are Kanit's
        h.dot = std::floor(U(css) / 12 * 1.15f + 0.4f);
        const GameFont* const own = g_look_letters && g_game_font && h.dot >= 2 ? g_game_font(font == g_fonts.heavy && css < 20 ? GameFace::Bold : GameFace::Plain) : nullptr;
        if (own && game_letters(*own, text, nullptr, [](const GameLetter*) {})) h.letters = own;
        h.font = g_fonts.bold;
    }
    h.px = text_px(h.font, css);
    return h;
}
float line_width(const Hand& h, const char* a, const char* b) {
    if (!h.letters) return h.font->CalcTextSizeA(h.px, FLT_MAX, 0, a, b).x;
    float w = 0;
    game_letters(*h.letters, a, b, [&](const GameLetter* l) { w += letter_dots(l); });
    return std::max(0.0f, w - 1) * h.dot;
}
std::string in_lines(const Hand& h, const char* text, float wrap) {
    return text_lines::wrapped(text, wrap, [&](const char* a, const char* b) { return line_width(h, a, b); });
}
// Each line of a text in the game's letters.
template <class Each>
void each_line(const std::string& text, Each&& each) {
    for (size_t from = 0; from <= text.size();) {
        const size_t to = std::min(text.find('\n', from), text.size());
        each(text.c_str() + from, text.c_str() + to);
        from = to + 1;
    }
}
ImVec2 text_size(ImFont* font, float css, const char* text, float wrap = 0) {
    const Hand h = hand_of(font, css, text);
    const std::string lines = wrap > 0 ? in_lines(h, text, wrap) : std::string();
    const char* const shown = wrap > 0 ? lines.c_str() : text;
    if (!h.letters) return h.font->CalcTextSizeA(h.px, FLT_MAX, 0, shown);
    ImVec2 size(0, 0);
    each_line(shown, [&](const char* a, const char* b) { size.x = std::max(size.x, line_width(h, a, b)), size.y += h.px; });
    return size;
}
void text_at(ImDrawList* dl, ImFont* font, float css, ImVec2 pos, ImU32 col, const char* text, float wrap = 0) {
    const Hand h = hand_of(font, css, text);
    const std::string lines = wrap > 0 ? in_lines(h, text, wrap) : std::string();
    const char* const shown = wrap > 0 ? lines.c_str() : text;
    if (!h.letters) return dl->AddText(h.font, h.px, pos, col, shown);
    each_line(shown, [&](const char* a, const char* b) {
        const float up = float(h.letters->top + h.letters->bottom) * h.dot / 2;
        draw_letters(dl, *h.letters, std::floor(pos.x), std::floor(pos.y + h.px / 2 - up), h.dot, col, a, b, FLT_MAX);
        pos.y += h.px;
    });
}

// ImGui's own widgets are hardly used; its style only matters for scrollbars and popups.
void apply_style(float scale) {
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding = ImVec2(0, 0);
    s.FramePadding = ImVec2(10, 6);
    s.ItemSpacing = ImVec2(0, 0);
    s.WindowBorderSize = s.PopupBorderSize = s.ChildBorderSize = 0;
    s.WindowRounding = s.PopupRounding = s.ChildRounding = 0;
    s.ScrollbarRounding = 5;
    ImVec4* col = s.Colors;
    col[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(kInk);
    col[ImGuiCol_TextDisabled] = ImGui::ColorConvertU32ToFloat4(kMute);
    col[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
    col[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    col[ImGuiCol_PopupBg] = ImVec4(0.024f, 0.063f, 0.173f, 0.96f);
    col[ImGuiCol_Border] = ImVec4(0.47f, 0.75f, 1, 0.28f);
    col[ImGuiCol_ModalWindowDimBg] = ImVec4(0.012f, 0.027f, 0.078f, 0.6f);
    // The launcher's scrollbars: thin, rounded, cyan when hovered and blue when held.
    col[ImGuiCol_ScrollbarBg] = ImVec4(0.024f, 0.063f, 0.173f, 0.35f);
    col[ImGuiCol_ScrollbarGrab] = ImVec4(0.47f, 0.75f, 1, 0.28f);
    col[ImGuiCol_ScrollbarGrabHovered] = ImGui::ColorConvertU32ToFloat4(kCyan);
    col[ImGuiCol_ScrollbarGrabActive] = ImGui::ColorConvertU32ToFloat4(kBlue);
    col[ImGuiCol_NavCursor] = ImVec4(0, 0, 0, 0);  // the widgets draw their own (yellow, slanted)
    s.ScaleAllSizes(scale);
}

// ===========================================================================================
// Slanted shapes
// ===========================================================================================

// A point of a shape slanted like the launcher's skewX(): x moves by (cy - y) * t, so the top
// leans right and the bottom left, around the shape's middle line cy.
ImVec2 slant(float x, float y, float cy, float t) { return ImVec2(x + (cy - y) * t, y); }

// The box lo-hi with its corners rounded by r (the launcher's border-radius, applied before
// the slant like in CSS), slanted around the line cy, as the draw list's current path.
void slanted_path(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float t, float cy, float r, ImDrawFlags corners) {
    if (cy < 0) cy = (lo.y + hi.y) / 2;
    dl->PathClear();
    r = std::min(r, std::min(hi.x - lo.x, hi.y - lo.y) / 2);
    if (r < 0.5f || !(corners & ImDrawFlags_RoundCornersAll)) {
        dl->PathRect(lo, hi, 0, ImDrawFlags_RoundCornersNone);
    } else {
        // Each rounded corner in 8 steps: ImGui's own arcs have 2 or 3 at these radii, and once
        // slanted, the sharp corner's few steps turned so much that a stroke along them thinned
        // at the bend (a "micro-gap" in the yellow focus outline, owner's test of 0.1.32).
        const ImVec2 c[4] = {{lo.x, lo.y}, {hi.x, lo.y}, {hi.x, hi.y}, {lo.x, hi.y}};
        const ImDrawFlags round[4] = {ImDrawFlags_RoundCornersTopLeft, ImDrawFlags_RoundCornersTopRight,
                                      ImDrawFlags_RoundCornersBottomRight, ImDrawFlags_RoundCornersBottomLeft};
        const float sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
        for (int k = 0; k < 4; k++) {
            if (!(corners & round[k])) {
                dl->PathLineTo(c[k]);
                continue;
            }
            const ImVec2 center(c[k].x + sx[k] * r, c[k].y + sy[k] * r);
            const float a0 = IM_PI * (1.0f + 0.5f * float(k));  // top left: from the left side, clockwise
            dl->PathArcTo(center, r, a0, a0 + IM_PI / 2, 8);
        }
    }
    for (ImVec2& p : dl->_Path) p = slant(p.x, p.y, cy, t);
}

// Filled, shading from `left` to `right` across its width.
void fill(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float t, ImU32 left, ImU32 right, float cy = -1, float r = 0,
          ImDrawFlags corners = ImDrawFlags_RoundCornersAll) {
    slanted_path(dl, lo, hi, t, cy, r, corners);
    const int first = dl->VtxBuffer.Size;
    dl->PathFillConvex(left);
    if (right != left) {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, ImVec2(lo.x, lo.y), ImVec2(hi.x, lo.y),
                                                      left, right);
    }
}

// Strokes the draw list's current path, a closed convex shape, as a filled ring of the same
// width everywhere, then clears the path. PathStroke thinned at the acute bottom-left bend of
// the slanted shapes (the yellow focus outline looked "bitten" there, owner's test of 0.1.32):
// a whole-pixel width takes ImGui's textured lines, whose texture is stretched across each
// segment's two triangles, and a segment that bends a lot is no rectangle. Here each point is
// moved along its exact miter (the corner of the two neighbouring edges' offset lines), so the
// ring's inner and outer edges are at half the width from the path on every side and bend, and
// the edge fringes (one output pixel of fade, as ImGui's antialiasing) are built the same way.
void stroke_ring(ImDrawList* dl, ImU32 col, float thickness) {
    ImVector<ImVec2>& path = dl->_Path;
    std::vector<ImVec2> p;
    p.reserve(size_t(path.Size));
    for (const ImVec2& q : path) {
        if (p.empty() || std::fabs(q.x - p.back().x) + std::fabs(q.y - p.back().y) > 1e-3f) p.push_back(q);
    }
    while (p.size() > 1 && std::fabs(p[0].x - p.back().x) + std::fabs(p[0].y - p.back().y) <= 1e-3f) p.pop_back();
    dl->PathClear();
    const int n = int(p.size());
    if (n < 3 || (col & IM_COL32_A_MASK) == 0) return;
    float area = 0;
    for (int i = 0; i < n; i++) {
        const ImVec2& a = p[i];
        const ImVec2& b = p[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    const float side = area > 0 ? 1.0f : -1.0f;
    // The outward unit normal of each edge i (from point i to point i + 1).
    std::vector<ImVec2> normal(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) {
        const ImVec2 d(p[(i + 1) % n].x - p[i].x, p[(i + 1) % n].y - p[i].y);
        const float len = std::max(1e-6f, std::sqrt(d.x * d.x + d.y * d.y));
        normal[size_t(i)] = ImVec2(side * d.y / len, -side * d.x / len);
    }
    // The miter of each point: moved by m * w, it is at the distance w from both its edges' lines.
    std::vector<ImVec2> miter(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) {
        const ImVec2& a = normal[size_t((i + n - 1) % n)];
        const ImVec2& b = normal[size_t(i)];
        const float k = 1.0f / std::max(0.1f, 1.0f + a.x * b.x + a.y * b.y);
        miter[size_t(i)] = ImVec2((a.x + b.x) * k, (a.y + b.y) * k);
    }
    const bool aa = (dl->Flags & ImDrawListFlags_AntiAliasedLines) != 0;
    const float fringe = aa ? dl->_FringeScale : 0.0f;
    const float half = thickness / 2;
    const float core = std::max(0.0f, half - fringe / 2);
    // Four rings of points, from the outside in: fade, solid, solid, fade (two without antialiasing).
    const float offset[4] = {half + fringe / 2, core, -core, -half - fringe / 2};
    const int first = aa ? 0 : 1, rings = aa ? 4 : 2;
    const ImU32 clear = col & ~IM_COL32_A_MASK;
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(n * (rings - 1) * 6, n * rings);
    const unsigned int base = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; i++) {
        const unsigned int here = base + unsigned(i * rings), next = base + unsigned(((i + 1) % n) * rings);
        for (int r = 0; r + 1 < rings; r++) {
            dl->PrimWriteIdx(ImDrawIdx(here + unsigned(r)));
            dl->PrimWriteIdx(ImDrawIdx(next + unsigned(r)));
            dl->PrimWriteIdx(ImDrawIdx(next + unsigned(r + 1)));
            dl->PrimWriteIdx(ImDrawIdx(here + unsigned(r)));
            dl->PrimWriteIdx(ImDrawIdx(next + unsigned(r + 1)));
            dl->PrimWriteIdx(ImDrawIdx(here + unsigned(r + 1)));
        }
    }
    for (int i = 0; i < n; i++) {
        for (int r = first; r < first + rings; r++) {
            const float w = offset[r];
            const ImVec2 at(p[size_t(i)].x + miter[size_t(i)].x * w, p[size_t(i)].y + miter[size_t(i)].y * w);
            dl->PrimWriteVtx(at, uv, (r == 0 || r == 3) ? clear : col);
        }
    }
}

// The edge of a slanted shape. A stroke about one pixel wide breaks up on the slanted sides:
// each row puts the line either on one pixel or across two at half strength, so with the
// launcher's faint edge colours every third row nearly vanishes and the edge looks dashed.
// Thin strokes are drawn a little over two pixels wide instead, faded to keep the same amount of ink (at
// least one pixel's worth, as ImGui gives to thinner lines): every row then shows the same.
void outline(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float t, ImU32 col, float thickness, float cy = -1, float r = 0) {
    const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);  // output pixels per unit
    constexpr float kEven = 2.3f;  // at 2, a side whose pixels fall between two columns still paled by a third
    if (thickness * px < kEven) {
        col = faded(col, std::max(1.0f, thickness * px) / kEven);
        thickness = kEven / px;
    }
    slanted_path(dl, lo, hi, t, cy, r, ImDrawFlags_RoundCornersAll);
    stroke_ring(dl, col, thickness);
}

// A soft shadow under a shape, as the launcher's box-shadow draws it: the shape moved down by
// `dy` and blurred by a Gaussian of sigma blur/2, so the colour is at half strength on the
// edge and fades to nothing at `blur` from it. Drawn as stacked layers whose opacities add up
// to that curve. Not clipped to the window, like the launcher's shadows, unless `inside`: in a page that scrolls.
void glow(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float t, ImU32 col, float blur, float dy, float r = -1, bool inside = false) {
    if (blur <= 0) return;
    if (r < 0) r = U(4);
    const float strength = ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
    const float sigma = blur / 2;
    const int layers = std::clamp(int(blur / std::max(U(2), 2.0f)), 6, 16);
    const float step = 2 * blur / float(layers);
    const float limit = std::min(hi.x - lo.x, hi.y - lo.y) / 2 - 1;
    auto level = [&](float e) { return strength * 0.5f * std::erfc(e / (sigma * 1.41421356f)); };
    if (!inside) dl->PushClipRectFullScreen();
    float below = 0;  // opacity already laid by the wider layers
    for (int i = 0; i < layers; i++) {
        const float e = blur - step * (float(i) + 0.5f);  // this layer's edge, outwards from the shape
        if (e < -limit) break;
        const float want = level(e);
        const float alpha = below >= 1 ? 0 : 1 - (1 - want) / (1 - below);
        below = want;
        if (alpha <= 0.002f) continue;
        const ImU32 c = faded(col, alpha / strength);
        fill(dl, ImVec2(lo.x - e, lo.y + dy - e), ImVec2(hi.x + e, hi.y + dy + e), t, c, c, -1, std::max(0.0f, r + e));
    }
    if (!inside) dl->PopClipRect();
}

#include "theme.h"
#include "look.h"

// The yellow cursor of keyboard and gamepad navigation, around the item just added.
// The widgets are invisible buttons drawn over: since ImGui 1.91 an InvisibleButton is left out of
// keyboard and gamepad navigation unless asked, which made the pause menu unusable with a
// gamepad (the D-pad moved nothing, A and B did nothing on the page).
constexpr ImGuiButtonFlags kNavButton = ImGuiButtonFlags_EnableNav;
constexpr size_t kChatDraftBytes = 300 * 4 + 1;  // the server's 300 characters, in UTF-8

// The cursor shows only to who moves it: after an arrow, Tab or a gamepad, until the mouse is used. A menu opened
// with Esc, F or T has none (it was on every menu at once: owner, 2026-12-23).
bool g_nav_ring = false;
bool nav_focused() { return ImGui::IsItemFocused() && GImGui->NavCursorVisible && g_nav_ring; }
// ImGui moves the cursor to another window at a press of X / Square (Alt on a keyboard), its own window switch, and
// so back to the top of the menu: those keys are held in our name, which leaves IsKeyPressed as it is.
void keep_window_keys() {
    for (const ImGuiKey key : {ImGuiKey_NavGamepadMenu, ImGuiKey_LeftAlt, ImGuiKey_RightAlt})
        if (!ImGui::GetKeyData(key)->Down) ImGui::SetKeyOwner(key, ImHashStr("window keys"));
}
// The button just given to a binding does nothing else until it is released: A asked again, B went back.
void lock_gamepad_keys() {
    for (int key = ImGuiKey_Gamepad_BEGIN; key < ImGuiKey_Gamepad_END; key++)
        ImGui::SetKeyOwner(ImGuiKey(key), ImHashStr("binding"), ImGuiInputFlags_LockUntilRelease);
}
void draw_focus_ring(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float t) {
    // A whole number of output pixels (at least 2): a fractional width left the slanted sides and
    // the bends unevenly covered, some rows fainter than others.
    const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
    const float width = std::max(g_high_contrast ? 3.0f : 2.0f, std::round(U(g_high_contrast ? 3.5f : 2) * px)) / px;
    // The slant moves the outline's bottom-left corner left of the item, past the left edge of
    // the column it is in, whose clip rect cut it off: the outline looked "bitten" where the slanted
    // side meets the bottom (owner's test of 0.1.32). The clip rect is widened by that overhang,
    // sideways only, so a page scrolled under its header still hides the outline there.
    const float reach = U(3) + ((hi.y - lo.y) / 2 + U(3)) * std::fabs(t) + width + 1;
    const ImVec4 clip = dl->_ClipRectStack.back();
    dl->PushClipRect(ImVec2(clip.x - reach, clip.y), ImVec2(clip.z + reach, clip.w), false);
    outline(dl, ImVec2(lo.x - U(3), lo.y - U(3)), ImVec2(hi.x + U(3), hi.y + U(3)), t, g_look ? g_look->focus : kYellow, width, -1, U(5));
    dl->PopClipRect();
}
void focus_ring(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float t) {
    if (!nav_focused()) return;
    if (g_look) t = 0;  // no slant
    draw_focus_ring(dl, lo, hi, t);
}

bool item_disabled() { return (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0; }

// One of the launcher's icons (icons_embedded.h), `size` pixels square around `center`,
// slanted by `t`: the main shapes in `main`, the cut-outs in `cut`.
void icon(ImDrawList* dl, const std::string& name, ImVec2 center, float size, ImU32 main, ImU32 cut, float t = kIconSkew) {
    const icons::Icon* found = nullptr;
    for (const icons::Icon& candidate : icons::kAll) {
        if (name == candidate.name) found = &candidate;
    }
    if (!found) return;
    const float k = size / 24;
    std::vector<ImVec2> points;
    for (int p = 0; p < found->count; p++) {
        const icons::Poly& poly = found->polys[p];
        points.clear();
        for (int i = 0; i < poly.count; i++) {
            const float x = poly.points[2 * i] - 12, y = poly.points[2 * i + 1] - 12;
            points.push_back(ImVec2(center.x + (x - y * t) * k, center.y + y * k));
        }
        const ImU32 col = poly.layer == 0 ? main : poly.layer == 1 ? cut : faded(IM_COL32_WHITE, 0.35f * ((main >> 24) / 255.0f));
        dl->AddConcavePolyFilled(points.data(), int(points.size()), col);
    }
}

// ===========================================================================================
// Widgets (app.css: .sk, .act, .toggle, .seg, .slider, .key, .glyph)
// ===========================================================================================

enum class SkSize { Sm, Md, Lg, Side };
float g_side_font = 13.5f;  // of the pages' names; a theme has them larger
struct SkMetrics {
    float height, pad, font;
};
SkMetrics metrics(SkSize size) {
    switch (size) {
        case SkSize::Sm: return {30, 14, 12.5f};
        case SkSize::Lg: return {46, 18, 13.5f};
        case SkSize::Side: return {38, 18, g_side_font};
        default: return {36, 18, 13.5f};
    }
}

enum class Tone { Glass, On, Red };

// The natural width of a .sk, in screen pixels: its padding, icon and label.
// A label may carry a small note after kSubLabel ("1080p" kSubLabel "×6"): the note is drawn
// smaller and fainter beside the label (the 3D resolution's multiple).
constexpr char kSubLabel = '\x1f';

// The label's width, its note included.
float label_width(const char* label, float font) {
    const char* sub = std::strchr(label, kSubLabel);
    if (!sub) return text_size(g_fonts.label, font, label).x;
    const std::string main(label, sub);
    return text_size(g_fonts.label, font, main.c_str()).x + U(4) + text_size(g_fonts.text, font * 0.8f, sub + 1).x;
}

// Draws it from x, centred on the line cy.
void draw_label(ImDrawList* dl, float x, float cy, float font, ImU32 ink, const char* label) {
    const char* sub = std::strchr(label, kSubLabel);
    const std::string main = sub ? std::string(label, sub) : std::string(label);
    const ImVec2 ts = text_size(g_fonts.label, font, main.c_str());
    text_at(dl, g_fonts.label, font, ImVec2(x, cy - ts.y / 2), ink, main.c_str());
    if (!sub) return;
    const float small = font * 0.8f;
    const ImVec2 ss = text_size(g_fonts.text, small, sub + 1);
    text_at(dl, g_fonts.text, small, ImVec2(x + ts.x + U(4), cy - ss.y / 2 + U(1)), faded(ink, 0.65f), sub + 1);
}

// The same in a room that it must not leave: the game's letters get smaller by whole dots only, so a label they are still
// too wide for is written in the font.
void draw_label_in(ImDrawList* dl, float x, float cy, float font, float room, ImU32 ink, const char* label) {
    const bool letters = g_look_letters;
    if (letters && label_width(label, font) > room + 1) g_look_letters = false;
    draw_label(dl, x, cy, font, ink, label);
    g_look_letters = letters;
}

float sk_width(const char* label, const char* icon_name, SkSize size) {
    const SkMetrics m = metrics(size);
    float w = U(m.pad * 2);
    if (label && *label) w += label_width(label, m.font);
    if (icon_name) w += U(16) + (label && *label ? U(10) : 0);
    return w;
}

// The launcher's .sk: a slanted glass shape (Tone::Glass), the chosen one in blue with its
// yellow notch (Tone::On) or the red one. `width` 0 fits the content, a negative one takes the
// rest of the line; the content is centred or, with `left`, starts at the padding. It is an
// invisible button underneath, so keyboard and gamepad navigation treat it like any other.
bool sk(const char* label, const char* icon_name, Tone tone, SkSize size, float width = 0, bool left = false,
        const char* id = nullptr, float height_css = 0) {
    SkMetrics m = metrics(size);
    if (height_css > 0) m.height = height_css;
    const float natural = sk_width(label, icon_name, size);
    if (width == 0) width = natural;
    if (width < 0) width = ImGui::GetContentRegionAvail().x;
    const float height = U(m.height);
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + width, lo.y + height);
    const bool disabled = item_disabled();
    const bool pressed = ImGui::InvisibleButton(id ? id : label, ImVec2(width, height), kNavButton);
    const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float alpha = disabled ? 0.45f : 1;

    ImU32 ink = kSkInk, main = kIconBlue, cut = rgba(10, 26, 66);
    const float skew = g_look ? 0 : kIconSkew;
    if (g_look) {
        const bool lit = (hovered || held) && !disabled, row = size == SkSize::Side || size == SkSize::Lg, dark = orange_look();
        if (row) look_row(dl, lo, hi, tone == Tone::On, lit);
        else look_pill(dl, lo, hi, tone == Tone::On ? Pill::On : tone == Tone::Red ? Pill::Red : Pill::Rest, lit, alpha);
        ink = main = dark || tone == Tone::On ? IM_COL32_WHITE : tone == Tone::Red ? g_look->red : g_look->ink;
        if (!dark && tone == Tone::Glass) main = g_look->title;
        cut = dark ? row ? tone == Tone::On || lit ? kDsChosen : kDsRow : rgba(57, 57, 57) : tone == Tone::On ? g_look->on : g_look->paper;
    } else if (tone == Tone::On) {
        fill(dl, lo, hi, kSkew, faded(on_left(), alpha), faded(on_right(), alpha), -1, U(3));
        const float cy = (lo.y + hi.y) / 2;
        // The notch: a yellow band against the left edge, then a dark blue line.
        fill(dl, lo, ImVec2(lo.x + U(5), hi.y), kSkew, faded(kYellow, alpha), faded(kYellow, alpha), cy, U(3), ImDrawFlags_RoundCornersLeft);
        fill(dl, ImVec2(lo.x + U(5), lo.y), ImVec2(lo.x + U(6), hi.y), kSkew, g_online_accent ? rgba(10, 70, 36) : rgba(13, 63, 174), g_online_accent ? rgba(10, 70, 36) : rgba(13, 63, 174), cy);
        fill(dl, ImVec2(lo.x + U(6), lo.y + U(1)), ImVec2(hi.x - U(1), lo.y + U(3)), kSkew, faded(IM_COL32_WHITE, 0.35f),
             faded(IM_COL32_WHITE, 0.35f), cy);
        outline(dl, lo, hi, kSkew, faded(on_edge(), alpha), U(1), -1, U(3));
        ink = IM_COL32_WHITE;
        main = IM_COL32_WHITE;
        cut = g_online_accent ? rgba(30, 140, 72) : rgba(34, 113, 242);
    } else if (tone == Tone::Red) {
        const ImU32 bg = rgba(160, 30, 40, held ? 0.75f : 0.55f);
        fill(dl, lo, hi, kSkew, bg, bg, -1, U(3));
        outline(dl, lo, hi, kSkew, hovered ? rgba(255, 150, 150, 0.8f) : rgba(255, 120, 120, 0.45f), U(1), -1, U(3));
        ink = main = rgba(255, 208, 208);
        cut = rgba(110, 20, 30);
    } else {
        const ImU32 bg = rgba(6, 16, 44, held ? 0.9f : 0.72f);
        fill(dl, lo, hi, kSkew, bg, bg, -1, U(3));
        outline(dl, lo, hi, kSkew, hovered && !disabled ? rgba(159, 211, 255, 0.6f) : rgba(120, 190, 255, 0.28f), U(1), -1, U(3));
    }
    focus_ring(dl, lo, hi, kSkew);

    // Content: [icon] [label], centred or from the padding (2 px further when chosen).
    // A label too long for the button (a long translation) first takes the padding (keeping
    // clear of the slanted edges and the notch) and a tighter icon gap, then is drawn smaller,
    // so it never runs over the edge.
    float content = natural - U(m.pad * 2);
    float font = m.font, gap = U(10);
    const float edge = U(m.height) * kSkew / 2 + U(3);
    const float room = width - 2 * edge - (tone == Tone::On ? U(5) : 0);
    if (content > width - U(m.pad * 2) && label && *label) {
        if (icon_name) {
            content -= gap - U(6);
            gap = U(6);
        }
        if (content > room) {
            const float label_w = content - (icon_name ? U(16) + gap : 0);
            const float fit = label_w > 0 ? (label_w - (content - room)) / label_w : 1;
            font = m.font * std::max(0.7f, fit);
            content -= label_w * (1 - font / m.font);
            // NTR_UI_AUDIT=1: name the labels that had to shrink, or still do not fit.
            static const bool audit = std::getenv("NTR_UI_AUDIT") != nullptr;
            if (audit) std::fprintf(stderr, "[ui-audit] %s: \"%s\" (%.0f%%)\n", content > room + 1 ? "overflow" : "shrunk", label, 100 * font / m.font);
        }
    }
    float x = left ? lo.x + U(m.pad) + (tone == Tone::On ? U(2) : 0) : lo.x + (width - content) / 2;
    const float cy = (lo.y + hi.y) / 2;
    if (icon_name) {
        icon(dl, icon_name, ImVec2(x + U(8), cy), U(g_look ? 19 : 16), faded(main, alpha), cut, skew);
        x += U(16) + (label && *label ? gap : 0);
    }
    if (label && std::strcmp(label, "\xC3\x97") == 0) {  // the close cross: drawn, the font's is tiny
        const ImVec2 c((lo.x + hi.x) / 2, cy);
        const float r = U(4.5f);
        dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), faded(ink, alpha), U(1.8f));
        dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), faded(ink, alpha), U(1.8f));
    } else if (label && *label) {
        draw_label_in(dl, x, cy, font, hi.x - edge - x, faded(ink, alpha), label);
    }
    return pressed && !disabled;
}

// The main action, in orange (.act): a white box with the play icon, the label in the title
// font, and stripes on the right.
bool act(const char* label, float width, float height_css = 52) {
    const float height = U(height_css);
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + width, lo.y + height);
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(width, height), kNavButton);
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cy = (lo.y + hi.y) / 2;
    if (g_look) {
        look_pill(dl, lo, hi, Pill::Main, hovered, 1);
        focus_ring(dl, lo, hi, 0);
        const float css = 22 * height_css / 52, side = U(26 * height_css / 52);
        const ImU32 ink = orange_look() ? IM_COL32_WHITE : kNight;
        const ImVec2 ts = text_size(g_fonts.label, css, label);
        const float x = lo.x + std::max(U(8), (width - side - U(10) - ts.x) / 2);
        icon(dl, "play", ImVec2(x + side / 2, cy), side, ink, ink, 0);
        text_at(dl, g_fonts.label, css, ImVec2(x + side + U(10), cy - ts.y / 2), ink, label);
        return pressed;
    }
    glow(dl, lo, hi, kSkew, rgba(255, 120, 20, 0.45f), U(30), U(10));
    fill(dl, lo, hi, kSkew, hovered ? rgba(255, 134, 40) : kOrange, hovered ? rgba(255, 214, 98) : rgba(255, 201, 77), -1, U(4));
    fill(dl, ImVec2(lo.x + U(2), lo.y + U(2)), ImVec2(hi.x - U(2), lo.y + U(5)), kSkew, faded(IM_COL32_WHITE, 0.4f),
         faded(IM_COL32_WHITE, 0.4f), cy);
    // Stripes, fading in from the left (the launcher's mask).
    const float s_hi = hi.x - U(16), s_lo = s_hi - U(70);
    for (float x = s_lo; x + U(3) <= s_hi; x += U(9)) {
        const float a = 0.28f * (x - s_lo) / (s_hi - s_lo);
        fill(dl, ImVec2(x, lo.y + U(6)), ImVec2(x + U(3), hi.y - U(6)), kSkew, faded(IM_COL32_WHITE, a), faded(IM_COL32_WHITE, a), cy);
    }
    outline(dl, lo, hi, kSkew, rgba(255, 233, 168), U(2), -1, U(4));
    focus_ring(dl, lo, hi, kSkew);
    // The box: white, its ring, a light orange bottom edge, the play icon.
    const float box_w = U(58 * height_css / 52), box_h = U(38 * height_css / 52);
    const ImVec2 b_lo(lo.x + U(10), cy - box_h / 2), b_hi(b_lo.x + box_w, b_lo.y + box_h);
    outline(dl, ImVec2(b_lo.x - U(1.5f), b_lo.y - U(1.5f)), ImVec2(b_hi.x + U(1.5f), b_hi.y + U(1.5f)), kSkew,
            faded(IM_COL32_WHITE, 0.3f), U(3), cy, U(4.5f));
    fill(dl, b_lo, b_hi, kSkew, IM_COL32_WHITE, IM_COL32_WHITE, cy, U(3));
    fill(dl, ImVec2(b_lo.x, b_hi.y - U(3)), b_hi, kSkew, rgba(255, 217, 168), rgba(255, 217, 168), cy, U(3), ImDrawFlags_RoundCornersBottom);
    icon(dl, "play", ImVec2((b_lo.x + b_hi.x) / 2 + U(1), cy - U(1)), U(24 * height_css / 52), kOrange, IM_COL32_WHITE);
    const float font = 24 * height_css / 52;
    const ImVec2 ts = text_size(g_fonts.heavy, font, label);
    const ImVec2 at(b_hi.x + U(14), cy - ts.y / 2);
    text_at(dl, g_fonts.heavy, font, ImVec2(at.x, at.y + U(2)), rgba(140, 50, 0, 0.55f), label);
    text_at(dl, g_fonts.heavy, font, at, IM_COL32_WHITE, label);
    return pressed;
}

// The slanted on / off switch (.toggle). True when it was flipped.
constexpr float kToggleW = 48, kToggleH = 24;
bool toggle(const char* id, bool& on) {
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + U(kToggleW), lo.y + U(kToggleH));
    const bool disabled = item_disabled();
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(U(kToggleW), U(kToggleH)), kNavButton) && !disabled;
    if (pressed) on = !on;
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float a = disabled ? 0.45f : 1, cy = (lo.y + hi.y) / 2;
    if (g_look) {
        const float side = hi.y - lo.y, r = orange_look() ? 0 : side / 2, in = U(orange_look() ? 5 : 3);
        look_field(dl, lo, hi, on, hovered && !disabled, a, r);
        const float kx = on ? hi.x - side : lo.x;
        dl->AddRectFilled(ImVec2(kx + in, lo.y + in), ImVec2(kx + side - in, hi.y - in), faded(on || !orange_look() ? IM_COL32_WHITE : g_look->field_edge, a), r);
        if (!orange_look() && !on) dl->AddRect(ImVec2(kx + in, lo.y + in), ImVec2(kx + side - in, hi.y - in), faded(g_look->field_edge, a), r, 0, dot_px(1));
        focus_ring(dl, lo, hi, 0);
        return pressed;
    }
    if (on) {
        fill(dl, lo, hi, kSkew, faded(on_left(), a), faded(on_right(), a), -1, U(3));
        outline(dl, lo, hi, kSkew, faded(on_edge(), a), U(1), -1, U(3));
    } else {
        fill(dl, lo, hi, kSkew, rgba(255, 255, 255, 0.08f), rgba(255, 255, 255, 0.08f), -1, U(3));
        outline(dl, lo, hi, kSkew, hovered ? rgba(159, 211, 255, 0.6f) : rgba(120, 190, 255, 0.3f), U(1), -1, U(3));
    }
    const float knob_x = lo.x + U(on ? 25 : 3);
    const ImU32 knob = faded(on ? IM_COL32_WHITE : rgba(127, 147, 187), a);
    fill(dl, ImVec2(knob_x, lo.y + U(4)), ImVec2(knob_x + U(18), lo.y + U(20)), kSkew, knob, knob, cy, U(2));
    focus_ring(dl, lo, hi, kSkew);
    return pressed;
}

// A row of small .sk (.seg), one of them chosen. Returns the index pressed, or -1.
float seg_width(const std::vector<std::string>& items) {
    float w = 0;
    for (const std::string& item : items) w += sk_width(item.c_str(), nullptr, SkSize::Sm);
    return w + U(4) * float(items.size() - 1);
}
// The rows a seg takes when it may be at most `max_w` wide: a choice that would pass the edge
// goes to the next row (the 3D resolution's seven sizes on a narrow window).
int seg_rows(const std::vector<std::string>& items, float max_w) {
    int rows = 1;
    float x = 0;
    for (const std::string& item : items) {
        const float w = sk_width(item.c_str(), nullptr, SkSize::Sm);
        if (x > 0 && x + w > max_w) {
            rows++;
            x = 0;
        }
        x += w + U(4);
    }
    return rows;
}
float opt_room() { return ImGui::GetContentRegionAvail().x - U(6); }

// The size opt() gives a seg: its natural width, or, too wide for its line, the whole line
// (opt then puts it under the text) and the rows it wraps to there.
ImVec2 seg_box(const std::vector<std::string>& items) {
    const float room = opt_room();
    const int rows = seg_rows(items, room);
    return ImVec2(rows > 1 ? room : seg_width(items), U(30) * float(rows) + U(4) * float(rows - 1));
}
// Choices side by side, wrapped to the space left on the line (seg_rows).
int seg(const char* id, const std::vector<std::string>& items, int chosen) {
    int pressed = -1;
    ImGui::PushID(id);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float max_w = ImGui::GetContentRegionAvail().x + 1;
    float x = start.x, y = start.y;
    for (size_t i = 0; i < items.size(); i++) {
        const float w = sk_width(items[i].c_str(), nullptr, SkSize::Sm);
        if (x > start.x && x + w > start.x + max_w) {
            x = start.x;
            y += U(30) + U(4);
        }
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushID(int(i));
        if (sk(items[i].c_str(), nullptr, int(i) == chosen ? Tone::On : Tone::Glass, SkSize::Sm, 0, false, "##item")) {
            pressed = int(i);
        }
        ImGui::PopID();
        x += w + U(4);
    }
    ImGui::PopID();
    return pressed;
}

// A list to choose from, closed: the choice in use and an arrow. Pressed, it opens under it (over it when there is no
// room) with every choice; A, Enter or a click takes one, B, Escape or a click beside closes it.
struct OpenList {
    int frame = -1;      // the last one that drew an open list
    bool close = false;  // asked from outside: the key of the menu
};
OpenList g_open_list;
constexpr float kListFont = 13, kListPad = 14, kListArrow = 24, kListIcon = 26;

float list_width(const std::vector<std::string>& items) {
    float w = U(150);
    for (const std::string& item : items) w = std::max(w, label_width(item.c_str(), kListFont) + U(kListPad * 2 + kListArrow));
    return std::min(w, opt_room());
}

// Returns the choice pressed, or -1. `other`: what the closed list says when none of them is chosen. `mark`: an icon
// before the choice, the list wider by kListIcon.
int list_box(const char* id, const std::vector<std::string>& items, int chosen, const char* other = "", const char* mark = nullptr) {
    ImGui::PushID(id);
    const bool disabled = item_disabled();
    const float marked = mark ? U(kListIcon) : 0, width = list_width(items) + marked;
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + width, lo.y + U(30));
    if (ImGui::InvisibleButton("##list", ImVec2(width, U(30)), kNavButton) && !disabled) ImGui::OpenPopup("##choices");
    const bool open = ImGui::IsPopupOpen("##choices"), lit = open || (ImGui::IsItemHovered() && !disabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float a = disabled ? 0.45f : 1, cy = (lo.y + hi.y) / 2;
    if (g_look) look_field(dl, lo, hi, false, lit, a, U(6));
    else fill(dl, lo, hi, kSkew, rgba(6, 16, 44, open ? 0.9f : 0.72f), rgba(6, 16, 44, open ? 0.9f : 0.72f), -1, U(3));
    if (!g_look) outline(dl, lo, hi, kSkew, lit ? rgba(159, 211, 255, 0.6f) : rgba(120, 190, 255, 0.28f), U(1), -1, U(3));
    // A long choice is drawn smaller rather than over the arrow.
    const auto choice = [&](ImDrawList* on, float x, float y, float room, ImU32 ink, const char* text) {
        const float w = label_width(text, kListFont);
        draw_label_in(on, x, y, kListFont * (w > room ? std::max(0.7f, room / w) : 1), room, ink, text);
    };
    if (mark) icon(dl, mark, ImVec2(lo.x + U(kListPad + 9), cy), U(18), g_look ? orange_look() ? kDsTitle : g_look->title : kIconBlue, rgba(6, 16, 44), 0);
    choice(dl, lo.x + U(kListPad) + marked, cy, width - marked - U(kListPad * 2 + kListArrow), faded(kInk, a), chosen >= 0 ? items[size_t(chosen)].c_str() : other);
    const ImVec2 c(hi.x - U(18), cy);
    const float r = U(4.5f), up = open ? -1.0f : 1.0f;
    const ImVec2 arrow[3] = {ImVec2(c.x - r, c.y - r * 0.5f * up), ImVec2(c.x, c.y + r * 0.6f * up), ImVec2(c.x + r, c.y - r * 0.5f * up)};
    dl->AddPolyline(arrow, 3, faded(g_look ? orange_look() ? kDsTitle : g_look->title : kIconBlue, a), 0, U(2));
    focus_ring(dl, lo, hi, kSkew);

    int pressed = -1;
    if (open) {
        const float row = U(32), pad = U(5), edge = U(8);
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const float under = vp->Pos.y + vp->Size.y - hi.y - U(3) - edge, over = lo.y - vp->Pos.y - U(3) - edge;
        const float wanted = row * float(items.size()) + 2 * pad;
        const bool below = under >= wanted || under >= over;
        const float height = std::min(wanted, below ? under : over);
        ImGui::SetNextWindowPos(ImVec2(lo.x, below ? hi.y + U(3) : lo.y - U(3) - height));
        ImGui::SetNextWindowSize(ImVec2(width, height));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, orange_look() ? 0 : U(4));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, g_look ? g_look->popup : g_high_contrast ? rgba(0, 0, 0) : rgba(9, 21, 54, 0.98f));
        ImGui::PushStyleColor(ImGuiCol_Border, g_look ? g_look->popup_edge : g_high_contrast ? rgba(255, 255, 255, 0.85f) : rgba(120, 190, 255, 0.5f));
        if (ImGui::BeginPopupEx(ImGui::GetID("##choices"), ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            if (ImGui::IsWindowAppearing()) g_open_list.close = false;  // asked of the list before
            g_open_list.frame = ImGui::GetFrameCount();
            ImDrawList* pl = ImGui::GetWindowDrawList();
            const float room = ImGui::GetContentRegionAvail().x;
            for (size_t i = 0; i < items.size(); i++) {
                const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + room, at.y + row);
                const bool now = int(i) == chosen;
                ImGui::PushID(int(i));
                if (ImGui::InvisibleButton("##choice", ImVec2(room, row), kNavButton)) pressed = int(i);
                ImGui::PopID();
                if (ImGui::IsWindowAppearing() && (now || (chosen < 0 && i == 0))) {
                    ImGui::SetItemDefaultFocus();
                    ImGui::SetScrollHereY();
                }
                if (now && g_look) pl->AddRectFilled(at, end, g_look->on, orange_look() ? 0 : U(4));
                else if (now) pl->AddRectFilledMultiColor(at, end, on_left(), on_right(), on_right(), on_left());
                else if (ImGui::IsItemHovered()) pl->AddRectFilled(at, end, g_look ? g_look->hover : rgba(120, 190, 255, 0.16f), U(3));
                if (nav_focused()) pl->AddRect(ImVec2(at.x + U(1), at.y + U(1)), ImVec2(end.x - U(1), end.y - U(1)), g_look ? g_look->focus : kYellow, U(3), 0, U(2));
                choice(pl, at.x + U(kListPad) - pad, (at.y + end.y) / 2, room - U(kListPad), now ? IM_COL32_WHITE : kSkInk, items[i].c_str());
            }
            if (pressed >= 0 || g_open_list.close) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        g_open_list.close = false;
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(4);
    }
    ImGui::PopID();
    return pressed;
}

// The launcher's bar (.bar): slanted at its right end, the filled part orange to yellow.
void bar(ImDrawList* dl, ImVec2 lo, float width, float height, float part) {
    if (g_look) {
        const float r = orange_look() ? 0 : height / 2;
        look_field(dl, lo, ImVec2(lo.x + width, lo.y + height), false, false, 1, r);
        const float done = std::floor(width * std::clamp(part, 0.0f, 1.0f));
        if (done >= height) dl->AddRectFilled(lo, ImVec2(lo.x + done, lo.y + height), orange_look() ? kDsChosen : g_look->on, r);
        return;
    }
    const ImVec2 track[4] = {lo, ImVec2(lo.x + width, lo.y), ImVec2(lo.x + width - U(6), lo.y + height), ImVec2(lo.x, lo.y + height)};
    dl->AddConvexPolyFilled(track, 4, rgba(255, 255, 255, 0.08f));
    const float w = width * std::clamp(part, 0.0f, 1.0f);
    if (w < U(1)) return;
    const ImVec2 done[4] = {lo, ImVec2(lo.x + w, lo.y), ImVec2(lo.x + std::max(0.0f, w - U(6)), lo.y + height),
                            ImVec2(lo.x, lo.y + height)};
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(done, 4, kOrange);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x + w, lo.y), kOrange, kYellow);
}

// A slider over lo..hi (.slider): the bar, its knob and the value. The value is stored only
// when released (or at each arrow press): storing it on every step would make the menu flicker.
constexpr float kSliderW = 250;
struct HeldSlider {
    ImGuiID id = 0;
    int value = 0;
};
HeldSlider g_held;

bool slider(const char* id, int& value, int lo_value, int hi_value, int step, const char* suffix) {
    const ImVec2 start = ImGui::GetCursorScreenPos();
    // Room for the widest value ("100 %"), so the knob never runs into it.
    const std::string widest = std::to_string(std::max(std::abs(lo_value), std::abs(hi_value))) + suffix;
    const float value_w = std::max(U(44), text_size(g_fonts.heavy, 15, widest.c_str()).x), gap = U(14);
    const float bar_w = U(kSliderW) - value_w - gap;
    const ImGuiID item = ImGui::GetID(id);
    int shown = g_held.id == item ? g_held.value : value;
    ImGui::InvisibleButton(id, ImVec2(bar_w, U(20)), kNavButton);
    bool commit = false;
    if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const float f = (ImGui::GetIO().MousePos.x - start.x) / bar_w;
        shown = std::clamp(int(std::lround(lo_value + f * (hi_value - lo_value))), lo_value, hi_value);
        g_held = {item, shown};
    } else if (g_held.id == item) {
        g_held.id = 0;
        commit = shown != value;
    }
    if (ImGui::IsItemFocused()) {
        // Left and right change the value: the navigation must not also leave the slider.
        const ImGuiDir dir = GImGui->NavMoveDir;
        if (GImGui->NavMoveSubmitted && (dir == ImGuiDir_Left || dir == ImGuiDir_Right)) ImGui::NavMoveRequestCancel();
        const bool left = ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft);
        const bool right = ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight);
        if (left || right) {
            shown = std::clamp(value + (right ? step : -step), lo_value, hi_value);
            commit = shown != value;
        }
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float part = float(shown - lo_value) / float(hi_value - lo_value);
    bar(dl, ImVec2(start.x, start.y + U(6)), bar_w, U(8), part);
    const float kx = start.x + (bar_w - U(6)) * part, ky = start.y + U(10);
    const ImVec2 k_lo(kx - U(5), ky - U(8)), k_hi(kx + U(5), ky + U(8));
    if (g_look) {
        const float r = orange_look() ? 0 : U(3);
        dl->AddRectFilled(ImVec2(k_lo.x - dot_px(1.5f), k_lo.y - dot_px(1.5f)), ImVec2(k_hi.x + dot_px(1.5f), k_hi.y + dot_px(1.5f)), orange_look() ? kDsBlack : g_look->on, r);
        dl->AddRectFilled(k_lo, k_hi, IM_COL32_WHITE, r);
    } else {
        glow(dl, k_lo, k_hi, kSkew, rgba(255, 200, 60, 0.45f), U(8), 0, U(3));
        fill(dl, k_lo, k_hi, kSkew, IM_COL32_WHITE, IM_COL32_WHITE, -1, U(3));
        outline(dl, k_lo, k_hi, kSkew, kYellow, U(1), -1, U(3));
    }
    focus_ring(dl, ImVec2(start.x, start.y + U(2)), ImVec2(start.x + bar_w, start.y + U(18)), kSkew);
    const std::string text = std::to_string(shown) + suffix;
    const ImVec2 ts = text_size(g_fonts.heavy, 15, text.c_str());
    text_at(dl, g_fonts.heavy, 15, ImVec2(start.x + U(kSliderW) - ts.x, start.y + U(10) - ts.y / 2), kInk, text.c_str());
    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + U(20)));
    ImGui::Dummy(ImVec2(U(kSliderW), 0));
    if (commit) value = shown;
    return commit;
}

// A key cap (.key): its width in screen pixels, and drawing it with its left edge at x,
// centred on the line cy. Arrows come from Kanit, which has them (Barlow has not).
bool has_arrow(const char* text) { return std::strstr(text, "\xE2\x86") != nullptr; }
float key_width(const char* text) {
    return std::max(U(22), text_size(has_arrow(text) ? g_fonts.label : g_fonts.bold, 11, text).x + U(12));
}
PageTheme g_key_theme = PageTheme::None;  // while a menu in a theme draws itself: its keys are not blue in the two that have no blue ground
float draw_key(ImDrawList* dl, float x, float cy, const char* text) {
    const float w = key_width(text), h = U(20);
    const bool arcade = g_key_theme == PageTheme::Arcade, dark = g_key_theme == PageTheme::VictoryDark;
    const ImVec2 lo(x, cy - h / 2), hi(x + w, cy + h / 2);
    dl->AddRectFilled(lo, hi, arcade ? rgba(40, 16, 12) : dark ? rgba(32, 60, 128) : rgba(22, 36, 74), U(3));
    dl->AddRect(lo, hi, arcade ? rgba(168, 84, 40) : dark ? rgba(82, 116, 190) : rgba(44, 63, 112), U(3), 0, U(1));
    dl->AddLine(ImVec2(lo.x + U(2), hi.y - U(1)), ImVec2(hi.x - U(2), hi.y - U(1)), arcade ? rgba(18, 7, 6) : dark ? rgba(8, 17, 46) : rgba(8, 15, 36), U(2));
    ImFont* font = has_arrow(text) ? g_fonts.label : g_fonts.bold;
    const ImVec2 ts = text_size(font, 11, text);
    text_at(dl, font, 11, ImVec2(x + (w - ts.x) / 2, cy - ts.y / 2 - U(0.5f)), g_look ? IM_COL32_WHITE : kSkInk, text);
    return w;
}

// A gamepad pill (.glyph-sh): LB, RT, Menu...
float pill_width(const char* text) { return std::max(U(26), text_size(g_fonts.heavy, 10, text).x + U(10)); }
float draw_pill(ImDrawList* dl, float x, float cy, const char* text) {
    const float w = pill_width(text), h = U(18);
    const ImVec2 lo(x, cy - h / 2), hi(x + w, cy + h / 2);
    dl->AddRectFilled(lo, hi, rgba(17, 24, 46), U(3));
    dl->AddRect(lo, hi, rgba(255, 255, 255, 0.3f), U(3), 0, U(1));
    const ImVec2 ts = text_size(g_fonts.heavy, 10, text);
    text_at(dl, g_fonts.heavy, 10, ImVec2(x + (w - ts.x) / 2, cy - ts.y / 2), IM_COL32_WHITE, text);
    return w;
}

// Which naming a gamepad follows (Glyph.tsx): Xbox, PlayStation or Nintendo.
enum class Family { Xbox, PlayStation, Nintendo };

// [ui] button_icons, shared with the launcher (Settings > Controls): auto, xbox, playstation,
// nintendo or keyboard.
const char* const kIconChoices[] = {"auto", "xbox", "playstation", "nintendo", "keyboard"};

// A face button by position (0 south, 1 east, 2 west, 3 north), drawn like Glyph.tsx in a
// 22 px circle centred at c.
void draw_face(ImDrawList* dl, ImVec2 c, Family family, int position) {
    const float r = U(10);
    const ImU32 body = family == Family::Nintendo ? rgba(42, 47, 61) : rgba(17, 24, 46);
    dl->AddCircleFilled(c, r, body, 24);
    dl->AddCircle(c, r, rgba(255, 255, 255, 0.22f), 24, U(1.2f));
    if (family == Family::PlayStation) {
        const float w = U(1.9f);
        switch (position) {
            case 0:
                dl->AddLine(ImVec2(c.x - U(3.8f), c.y - U(3.8f)), ImVec2(c.x + U(3.8f), c.y + U(3.8f)), rgba(143, 178, 255), w);
                dl->AddLine(ImVec2(c.x + U(3.8f), c.y - U(3.8f)), ImVec2(c.x - U(3.8f), c.y + U(3.8f)), rgba(143, 178, 255), w);
                break;
            case 1: dl->AddCircle(c, U(4.4f), rgba(255, 107, 107), 16, w); break;
            case 2:
                dl->AddRect(ImVec2(c.x - U(4), c.y - U(4)), ImVec2(c.x + U(4), c.y + U(4)), rgba(242, 143, 208), U(0.6f), 0, w);
                break;
            default:
                dl->AddTriangle(ImVec2(c.x, c.y - U(4.6f)), ImVec2(c.x + U(4.8f), c.y + U(3.6f)), ImVec2(c.x - U(4.8f), c.y + U(3.6f)),
                                rgba(79, 209, 165), w);
                break;
        }
        return;
    }
    static const char* const kXbox[] = {"A", "B", "X", "Y"};
    static const char* const kNintendo[] = {"B", "A", "Y", "X"};
    static const ImU32 kXboxColours[] = {rgba(95, 211, 95), rgba(255, 90, 90), rgba(79, 163, 255), rgba(255, 204, 51)};
    const char* letter = family == Family::Nintendo ? kNintendo[position] : kXbox[position];
    const ImU32 col = family == Family::Nintendo ? IM_COL32_WHITE : kXboxColours[position];
    const ImVec2 ts = text_size(g_fonts.heavy, 12, letter);
    text_at(dl, g_fonts.heavy, 12, ImVec2(c.x - ts.x / 2, c.y - ts.y / 2), col, letter);
}

// The d-pad (Glyph.tsx's dpad), with the arrow of `direction` (0 up, 1 down, 2 left, 3 right;
// -1 for up and down, as in the footer).
void draw_dpad(ImDrawList* dl, ImVec2 c, int direction) {
    const float k = U(1);
    auto p = [&](float x, float y) { return ImVec2(c.x + (x - 11) * k, c.y + (y - 11) * k); };
    const ImVec2 cross[12] = {p(8, 1.5f), p(14, 1.5f), p(14, 8), p(20.5f, 8), p(20.5f, 14), p(14, 14),
                              p(14, 20.5f), p(8, 20.5f), p(8, 14), p(1.5f, 14), p(1.5f, 8), p(8, 8)};
    dl->AddConcavePolyFilled(cross, 12, rgba(17, 24, 46));
    dl->AddPolyline(cross, 12, rgba(255, 255, 255, 0.3f), ImDrawFlags_Closed, U(1.1f));
    auto arrow = [&](int d) {
        switch (d) {
            case 0: dl->AddTriangleFilled(p(11, 3.6f), p(13.4f, 6.6f), p(8.6f, 6.6f), IM_COL32_WHITE); break;
            case 1: dl->AddTriangleFilled(p(11, 18.4f), p(8.6f, 15.4f), p(13.4f, 15.4f), IM_COL32_WHITE); break;
            case 2: dl->AddTriangleFilled(p(3.6f, 11), p(6.6f, 8.6f), p(6.6f, 13.4f), IM_COL32_WHITE); break;
            default: dl->AddTriangleFilled(p(18.4f, 11), p(15.4f, 13.4f), p(15.4f, 8.6f), IM_COL32_WHITE); break;
        }
    };
    if (direction < 0) {
        arrow(0);
        arrow(1);
        if (direction == -2) arrow(2), arrow(3);
    } else {
        arrow(direction);
    }
}

// ===========================================================================================
// The panel and its rows (.vp, .vt, .opt)
// ===========================================================================================

// The launcher's panel: a navy gradient, a cyan-to-blue strip on the top left and a faint
// hexagon pattern.
void panel_back(ImDrawList* dl, ImVec2 lo, ImVec2 hi) {
    if (g_look) return look_panel(dl, lo, hi);
    {  // rounded by 4 px, shading from top to bottom
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(lo, hi, rgba(10, 24, 62, 0.97f), U(4));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), rgba(10, 24, 62, 0.97f),
                                                      rgba(6, 14, 40, 0.98f));
    }
    dl->PushClipRect(ImVec2(lo.x + U(2), lo.y + U(2)), ImVec2(hi.x - U(2), hi.y - U(2)), true);
    const float cw = U(30), ch = U(52), k = cw / 41.57f;
    const ImU32 hex = rgba(255, 255, 255, 0.06f);
    for (float y = lo.y; y < hi.y; y += ch) {
        for (float x = lo.x; x < hi.x; x += cw) {
            auto p = [&](float px, float py) { return ImVec2(x + px * k, y + py * k); };
            const ImVec2 h[6] = {p(20.78f, 0), p(41.57f, 12), p(41.57f, 36), p(20.78f, 48), p(0, 36), p(0, 12)};
            dl->AddPolyline(h, 6, hex, ImDrawFlags_Closed, 1.0f);
            dl->AddLine(p(20.78f, 48), p(20.78f, 72), hex, 1.0f);
        }
    }
    dl->PopClipRect();
    dl->AddRect(lo, hi, rgba(120, 190, 255, 0.12f), U(4), 0, 1.0f);
    const float strip_end = lo.x + (hi.x - lo.x) * 0.62f;
    const ImVec2 strip[4] = {lo, ImVec2(strip_end, lo.y), ImVec2(strip_end - U(6), lo.y + U(3)), ImVec2(lo.x, lo.y + U(3))};
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(strip, 4, accent());
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(strip_end, lo.y), accent(), accent_end());
}

ImU32 title_ink() { return g_look ? g_look->title : kYellow; }

// A section title inside the panel (.vt): yellow, in the title font.
void section(const char* title, bool first = false) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();
    if (!first) at.y += U(16);
    const float css = 12.5f;
    const ImVec2 ts = text_size(g_fonts.heavy, css, title);
    text_at(dl, g_fonts.heavy, css, at, title_ink(), title);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y + U(2)));
    ImGui::Dummy(ImVec2(1, 0));
}

// A section that opens and closes with a press on its title.
bool fold(const char* title, bool& open) {
    const ImVec2 lo(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + U(12));
    const ImVec2 ts = text_size(g_fonts.heavy, 12.5f, title), hi(lo.x + ts.x + U(34), lo.y + ts.y + U(10));
    ImGui::SetCursorScreenPos(lo);
    if (ImGui::InvisibleButton(title, ImVec2(hi.x - lo.x, hi.y - lo.y), kNavButton)) open = !open;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = ImGui::IsItemHovered() ? kInk : title_ink();
    text_at(dl, g_fonts.heavy, 12.5f, ImVec2(lo.x, lo.y + U(5)), ink, title);
    const ImVec2 c(lo.x + ts.x + U(18), (lo.y + hi.y) / 2);
    const float r = U(4.5f), up = open ? -1.0f : 1.0f;
    const ImVec2 arrow[3] = {ImVec2(c.x - r, c.y - r * 0.5f * up), ImVec2(c.x, c.y + r * 0.6f * up), ImVec2(c.x + r, c.y - r * 0.5f * up)};
    dl->AddPolyline(arrow, 3, ink, 0, U(2));
    focus_ring(dl, lo, hi, 0);
    ImGui::SetCursorScreenPos(ImVec2(lo.x, hi.y));
    ImGui::Dummy(ImVec2(1, 0));
    return open;
}

// A light remark (.opt-note).
void note(const char* text) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();
    at.y += U(10);
    const float wrap = std::max(U(40), ImGui::GetContentRegionAvail().x);
    const float css = 12;
    const ImVec2 ts = text_size(g_fonts.text, css, text, wrap);
    text_at(dl, g_fonts.text, css, at, kMute, text, wrap);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y));
    ImGui::Dummy(ImVec2(1, 0));
}

// A remark that must be seen (how to use a setting): yellow, a little larger than note().
void tip(const char* text) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();
    at.y += U(8);
    const float wrap = std::max(U(40), ImGui::GetContentRegionAvail().x);
    const ImVec2 ts = text_size(g_fonts.label, 13.5f, text, wrap);
    text_at(dl, g_fonts.label, 13.5f, at, title_ink(), text, wrap);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y + U(8)));
    ImGui::Dummy(ImVec2(1, 0));
}

// A setting (.opt): its name and description on the left, its control on the right (under them on a
// narrow panel, or when a long description would make a tall thin column), and a faint line below. `control` draws a control of cw x ch screen
// pixels from the cursor.
void opt(const char* name, const char* desc, float cw, float ch, const std::function<void()>& control, bool dim = false) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    constexpr float name_css = 14.5f, desc_css = 12.0f;
    const float width = ImGui::GetContentRegionAvail().x;
    bool stacked = cw > width * 0.6f;
    float text_w = 0, text_h = 0;
    ImVec2 ns, ds;
    auto measure = [&] {
        text_w = std::max(U(40), stacked ? width : width - cw - U(24));
        ns = text_size(g_fonts.label, name_css, name, text_w);
        ds = desc && *desc ? text_size(g_fonts.text, desc_css, desc, text_w) : ImVec2(0, 0);
        text_h = ns.y + ds.y;
    };
    measure();
    // Too wide to have the whole text beside it, it still goes on the line of the name when that is short.
    const auto headed = [&] { return stacked && text_size(g_fonts.label, name_css, name).x + U(24) + cw <= width; };
    const auto stacked_h = [&] { return headed() ? std::max(ns.y, ch) + U(4) + ds.y : text_h + U(8) + ch; };
    if (!stacked && text_h > ch) {
        const float beside = text_h;
        stacked = true;
        measure();
        if (stacked_h() >= beside) {
            stacked = false;
            measure();
        }
    }
    const float pad = U(8);
    const float height = stacked ? pad + stacked_h() + pad : pad + std::max(text_h, ch) + pad;
    const float a = dim ? 0.55f : 1;
    const bool on_line = headed();
    const float line = std::max(ns.y, ch);  // the name's and the control's, when they share it
    const float text_y = on_line ? p.y + pad + (line - ns.y) / 2 : stacked ? p.y + pad : p.y + (height - text_h) / 2;
    const float desc_y = on_line ? p.y + pad + line + U(4) : text_y + ns.y;
    text_at(dl, g_fonts.label, name_css, ImVec2(p.x, text_y), faded(kInk, a), name, text_w);
    if (ds.y > 0) text_at(dl, g_fonts.text, desc_css, ImVec2(p.x, desc_y), faded(kMute, a), desc, text_w);
    const ImVec2 at = on_line ? ImVec2(p.x + width - cw - U(4), p.y + pad + (line - ch) / 2) : stacked ? ImVec2(p.x + U(6), p.y + pad + text_h + U(8)) : ImVec2(p.x + width - cw - U(4), p.y + (height - ch) / 2);
    ImGui::SetCursorScreenPos(at);
    control();
    dl->AddLine(ImVec2(p.x, p.y + height - 0.5f), ImVec2(p.x + width, p.y + height - 0.5f), kLine, 1);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + height));
    ImGui::Dummy(ImVec2(width, 0));
}

// A confirmation, opened beforehand with ImGui::OpenPopup(id) from the same window: the
// launcher's panel, its title, the question, then Cancel (or `no`) and the confirming button
// (`yes` null: nothing to confirm, only `no`).
// True on the frame it is confirmed; `declined`, when given, is set on the frame it is closed
// without (Cancel, B / Circle or Escape).
bool ask_dialog(const char* id, const char* title, const char* question, const char* yes, bool danger,
                const char* no = nullptr, bool* declined = nullptr) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(U(460), vp->WorkSize.x * 0.9f), 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(26), U(22)));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
    const bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                                              ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (!open) return false;
    // The key of the menu closes the question, not the menu behind it (close_list).
    if (ImGui::IsWindowAppearing()) g_open_list.close = false;
    g_open_list.frame = ImGui::GetFrameCount();
    bool confirmed = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float wrap = std::max(U(40), ImGui::GetContentRegionAvail().x);
    const ImVec2 ts = text_size(g_fonts.heavy, 22, title);
    text_at(dl, g_fonts.heavy, 22, at, kInk, title);
    const ImVec2 qs = text_size(g_fonts.text, 14, question, wrap);
    text_at(dl, g_fonts.text, 14, ImVec2(at.x, at.y + ts.y + U(6)), kSkInk, question, wrap);
    const float row_y = at.y + ts.y + U(6) + qs.y + U(22);
    const char* cancel = no ? no : L("Cancel");
    const float w_cancel = sk_width(cancel, nullptr, SkSize::Md);
    const float w_yes = yes ? sk_width(yes, nullptr, SkSize::Md) + U(10) : 0;
    ImGui::SetCursorScreenPos(ImVec2(at.x + wrap - w_yes - w_cancel - U(6), row_y));
    bool closed = false;
    if (sk(cancel, nullptr, Tone::Glass, SkSize::Md)) closed = true;
    if (yes) {
        ImGui::SetCursorScreenPos(ImVec2(at.x + wrap - w_yes + U(4), row_y));
        if (sk(yes, nullptr, danger ? Tone::Red : Tone::On, SkSize::Md)) {
            confirmed = true;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SetItemDefaultFocus();
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || g_open_list.close) closed = true;
    g_open_list.close = false;
    if (closed && !confirmed) {
        ImGui::CloseCurrentPopup();
        if (declined) *declined = true;
    }
    dl->ChannelsSetCurrent(0);
    const ImVec2 wlo = ImGui::GetWindowPos(), whi(wlo.x + ImGui::GetWindowWidth(), wlo.y + ImGui::GetWindowHeight());
    if (!g_look) glow(dl, wlo, whi, 0, rgba(0, 0, 0, 0.5f), U(24), U(8));
    if (g_look) look_panel(dl, ImVec2(wlo.x + U(5), wlo.y + U(5)), ImVec2(whi.x - U(5), whi.y - U(6)));  // its own edge stays inside the window
    else panel_back(dl, wlo, whi);
    dl->ChannelsMerge();
    ImGui::EndPopup();
    return confirmed;
}

// ===========================================================================================
// The settings being edited
// ===========================================================================================

struct Session {
    Config* config = nullptr;
    std::string path;
    SettingsOptions options;
    bool write_failed = false;
};
Session g_session;

// Writes the settings file, then tells the caller.
void commit() {
    g_session.write_failed = !config_save(g_session.path, *g_session.config);
    if (g_session.options.on_change) g_session.options.on_change();
}

void store(const char* section_name, const char* key, const std::string& value) {
    g_session.config->set(section_name, key, value);
    commit();
}

std::string get(const char* section_name, const char* key) { return g_session.config->get(section_name, key); }
bool get_bool(const char* section_name, const char* key) { return g_session.config->get_bool(section_name, key); }

// Puts back the defaults of every key of these sections, and of `keys` ("section.key").
void restore_defaults(const std::vector<std::string>& sections, const std::vector<std::string>& keys = {}) {
    Config defaults;
    config_load("", defaults);
    for (const auto& [id, entry] : defaults.entries) {
        const size_t dot = id.find('.');
        if (dot == std::string::npos) continue;
        const std::string sec = id.substr(0, dot), key = id.substr(dot + 1);
        const bool whole = std::find(sections.begin(), sections.end(), sec) != sections.end();
        const bool listed = std::find(keys.begin(), keys.end(), id) != keys.end();
        // Not on the Display page: the hour and the weather, and the saved look, which waits for its return.
        const bool elsewhere = id == "video.sky_time" || id == "video.sky_weather" || id == "video.sky_seasons" || id == "video.lighting" || id == "video.ground_marks" ||
                               (!g_session.options.themes && (id == "video.theme" || id == "video.game_menus"));
        if ((whole && !elsewhere) || listed) g_session.config->set(sec, key, entry.value);
    }
    commit();
}

// The non-empty items of a comma-separated list, without their surrounding blanks.
std::vector<std::string> list_items(const std::string& list) {
    std::vector<std::string> items;
    size_t start = 0;
    while (start <= list.size()) {
        size_t comma = list.find(',', start);
        if (comma == std::string::npos) comma = list.size();
        const std::string piece = list.substr(start, comma - start);
        const size_t first = piece.find_first_not_of(" \t");
        if (first != std::string::npos) items.push_back(piece.substr(first, piece.find_last_not_of(" \t") - first + 1));
        start = comma + 1;
    }
    return items;
}

std::string join_items(const std::vector<std::string>& items) {
    std::string out;
    for (const std::string& item : items) out += (out.empty() ? "" : ", ") + item;
    return out;
}

bool same(const std::string& a, const char* b) { return SDL_strcasecmp(a.c_str(), b) == 0; }

// The index of [section] key's value in `values` (compared without case), else -1.
int value_index(const char* section_name, const char* key, const std::vector<const char*>& values) {
    const std::string current = get(section_name, key);
    for (size_t i = 0; i < values.size(); i++) {
        if (same(current, values[i])) return int(i);
    }
    return -1;
}

// A row with a list; returns the choice pressed, or -1.
int list_row(const char* name, const char* desc, const char* id, const std::vector<std::string>& labels, int chosen, bool disabled = false,
             const char* other = "") {
    int pressed = -1;
    opt(name, desc, list_width(labels), U(30), [&] {
        ImGui::BeginDisabled(disabled);
        pressed = list_box(id, labels, chosen, other);
        ImGui::EndDisabled();
    }, disabled);
    return pressed == chosen ? -1 : pressed;
}

// A setting another game has: shown for the day this one has it too (owner, 2026-12-26).
void missing_row(const char* name, const char* value) { list_row(name, L("Not in this game yet."), name, {value}, 0, true); }

// The same over a setting's values; `labels` are what the list shows. `instead`: the one in use when the setting's value
// is not among those offered (else the list shows that value).
void choice_row(const char* name, const char* desc, const char* section_name, const char* key,
                const std::vector<const char*>& values, const std::vector<std::string>& labels, bool disabled = false, int instead = -1) {
    const int now = value_index(section_name, key, values);
    const std::string raw = get(section_name, key);
    const int pressed = list_row(name, desc, key, labels, now < 0 ? instead : now, disabled, raw.c_str());
    if (pressed >= 0) store(section_name, key, values[size_t(pressed)]);
}

// A switch for a true / false setting; `disabled` dims it when it would have no effect.
void toggle_row(const char* name, const char* desc, const char* section_name, const char* key, bool disabled = false) {
    opt(name, desc, U(kToggleW), U(kToggleH), [&] {
        ImGui::BeginDisabled(disabled);
        bool on = get_bool(section_name, key);
        if (toggle(key, on)) store(section_name, key, on ? "true" : "false");
        ImGui::EndDisabled();
    }, disabled);
}

// ===========================================================================================
// Names of keys and gamepad inputs
// ===========================================================================================

// Keys are named by their place on the keyboard (keyboard.by_position), else by the name the
// layout prints on them (older files).
bool keys_by_position() { return g_session.config && get_bool("keyboard", "by_position"); }

// Switches keyboard.by_position and renames every key of [keyboard] so that each action keeps
// the same keys: by place, a key is saved under the name of its place on a US keyboard ("W");
// otherwise under the name the layout in use prints on it ("Z" on AZERTY).
void set_keys_by_position(bool on);

// A key as SDL names it in the .ini ("Return", "Right Shift"), as the player knows it: a key
// named by its place shows the name of the key at that place in the layout in use (W is Z on
// an AZERTY keyboard).
std::string key_label(const std::string& saved) {
    std::string name = saved;
    if (keys_by_position()) {
        const SDL_Scancode place = SDL_GetScancodeFromName(saved.c_str());
        const char* printed = place != SDL_SCANCODE_UNKNOWN ? SDL_GetKeyName(SDL_GetKeyFromScancode(place, SDL_KMOD_NONE, false)) : "";
        if (printed && *printed) name = printed;
    }
    if (same(name, "Up")) return "↑";
    if (same(name, "Down")) return "↓";
    if (same(name, "Left")) return "←";
    if (same(name, "Right")) return "→";
    if (same(name, "Return")) return L("Enter");
    if (same(name, "Escape")) return L("Esc");
    if (same(name, "Space")) return L("Space");
    if (same(name, "Backspace")) return L("Backspace");
    if (same(name, "Left Shift")) return L("Left Shift");
    if (same(name, "Right Shift")) return L("Right Shift");
    if (same(name, "Left Ctrl")) return L("Left Ctrl");
    if (same(name, "Right Ctrl")) return L("Right Ctrl");
    if (same(name, "Left Alt")) return "Alt";
    if (same(name, "Right Alt")) return "Alt Gr";
    if (same(name, "Delete")) return L("Delete");
    if (same(name, "Insert")) return L("Insert");
    if (same(name, "Home")) return L("Home");
    if (same(name, "End")) return L("End");
    if (same(name, "PageUp")) return L("Page Up");
    if (same(name, "PageDown")) return L("Page Down");
    if (same(name, "CapsLock")) return L("Caps Lock");
    if (name.rfind("Keypad ", 0) == 0) return L("Num ") + name.substr(7);
    return name;
}

// The SDL button a saved name stands for: a position (south...) or an SDL button name.
int named_button(const std::string& name) {
    static const std::pair<const char*, int> kPositions[] = {
        {"south", SDL_GAMEPAD_BUTTON_SOUTH}, {"east", SDL_GAMEPAD_BUTTON_EAST},
        {"west", SDL_GAMEPAD_BUTTON_WEST}, {"north", SDL_GAMEPAD_BUTTON_NORTH}};
    for (const auto& [position, button] : kPositions) {
        if (same(name, position)) return button;
    }
    return SDL_GetGamepadButtonFromString(name.c_str());
}

// The name an SDL gamepad button is saved under: the diamond's buttons by position.
std::string saved_button_name(int button) {
    switch (button) {
        case SDL_GAMEPAD_BUTTON_SOUTH: return "south";
        case SDL_GAMEPAD_BUTTON_EAST: return "east";
        case SDL_GAMEPAD_BUTTON_WEST: return "west";
        case SDL_GAMEPAD_BUTTON_NORTH: return "north";
        default: break;
    }
    const char* name = SDL_GetGamepadStringForButton(SDL_GamepadButton(button));
    return name ? name : "";
}

// The device used last (track_input_device): the keyboard, or a gamepad. Before any input,
// the first gamepad connected, else the keyboard.
struct LastDevice {
    bool known = false;
    bool gamepad = false;
    SDL_JoystickID pad = 0;
};
LastDevice g_last_device;
// The stylus (a click in the game, a finger) used after any key or button: the game's own pictures and words stay.
SDL_JoystickID g_held_pad = 0;  // the gamepad used last, with no key nor click since; 0: none
bool g_pad_gone = false;        // it was unplugged, and nothing was pressed since
bool g_stylus_last = false;

bool pad_connected() {
    int count = 0;
    SDL_JoystickID* pads = SDL_GetGamepads(&count);
    SDL_free(pads);
    return count > 0;
}

// The gamepad the icons follow: the one used last while it is connected, else the first one
// connected; 0 without any.
SDL_JoystickID followed_pad() {
    int count = 0;
    SDL_JoystickID* pads = SDL_GetGamepads(&count);
    SDL_JoystickID id = count > 0 ? pads[0] : 0;
    for (int i = 0; i < count; i++) {
        if (g_last_device.gamepad && pads[i] == g_last_device.pad) id = pads[i];
    }
    SDL_free(pads);
    return id;
}

// The gamepad the icons follow: its type and name (UNKNOWN and "" without one).
SDL_GamepadType connected_pad(std::string* name = nullptr) {
    const SDL_JoystickID id = followed_pad();
    if (name) {
        const char* n = id ? SDL_GetGamepadNameForID(id) : nullptr;
        *name = n ? n : "";
    }
    return id ? SDL_GetGamepadTypeForID(id) : SDL_GAMEPAD_TYPE_UNKNOWN;
}

// Auto: whether the device used last is a gamepad (before any input: whether one is connected).
bool gamepad_used_last() {
    if (!g_last_device.known) return pad_connected();
    return g_last_device.gamepad && followed_pad() == g_last_device.pad;
}

// The hints show a gamepad's buttons: when one was used last (auto), or the family chosen in
// button_icons; never with "keyboard".
bool pad_hints() {
    const std::string icons = g_session.config ? get("ui", "button_icons") : std::string();
    if (same(icons, "keyboard")) return false;
    if (same(icons, "xbox") || same(icons, "playstation") || same(icons, "nintendo")) return true;
    return gamepad_used_last();
}

Family family_of(SDL_GamepadType type) {
    const std::string icons = g_session.config ? get("ui", "button_icons") : std::string();
    if (same(icons, "xbox")) return Family::Xbox;
    if (same(icons, "playstation")) return Family::PlayStation;
    if (same(icons, "nintendo")) return Family::Nintendo;
    switch (type) {
        case SDL_GAMEPAD_TYPE_PS3:
        case SDL_GAMEPAD_TYPE_PS4:
        case SDL_GAMEPAD_TYPE_PS5:
            return Family::PlayStation;
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
            return Family::Nintendo;
        default:
            return Family::Xbox;  // also without a gamepad: the most common naming
    }
}

const char* const kArrows[] = {"↑", "↓", "←", "→"};

// How a binding is drawn: a key cap, a face button, the d-pad or a pill, then a caption.
struct InputView {
    enum class Kind { Key, Face, Dpad, Pill, Text } kind = Kind::Text;
    std::string text;     // the key cap's or the pill's text
    int position = 0;     // Face: 0 south, 1 east, 2 west, 3 north; Dpad: the direction
    std::string caption;  // after the glyph ("" for none)
};

InputView input_view(const std::string& input, bool gamepad, Family family) {
    InputView v;
    if (!gamepad) {
        v.kind = InputView::Kind::Key;
        v.text = key_label(input);
        return v;
    }
    const int f = int(family);
    auto pick = [&](const char* xbox, const char* ps, const char* nin) { return std::string(f == 0 ? xbox : f == 1 ? ps : nin); };
    const int button = named_button(input);
    const int positions[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH};
    for (int i = 0; i < 4; i++) {
        if (button == positions[i]) {
            v.kind = InputView::Kind::Face;
            v.position = i;
            return v;
        }
    }
    const int dpad[] = {SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT,
                        SDL_GAMEPAD_BUTTON_DPAD_RIGHT};
    for (int i = 0; i < 4; i++) {
        if (button == dpad[i]) {
            v.kind = InputView::Kind::Dpad;
            v.position = i;
            return v;
        }
    }
    v.kind = InputView::Kind::Pill;
    switch (button) {
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: v.text = pick("LB", "L1", "L"); return v;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: v.text = pick("RB", "R1", "R"); return v;
        case SDL_GAMEPAD_BUTTON_LEFT_STICK: v.text = pick("LS", "L3", "L"); v.caption = L("click"); return v;
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK: v.text = pick("RS", "R3", "R"); v.caption = L("click"); return v;
        case SDL_GAMEPAD_BUTTON_START: v.text = pick("Menu", "Options", "+"); return v;
        case SDL_GAMEPAD_BUTTON_BACK: v.text = pick("View", "Share", "-"); return v;
        case SDL_GAMEPAD_BUTTON_GUIDE: v.text = pick("Xbox", "PS", "Home"); return v;
        default: break;
    }
    // Axes: the triggers, and a stick's direction with its sign ("lefty-" is the left stick up).
    std::string axis = input;
    char sign = 0;
    if (!axis.empty() && (axis.back() == '+' || axis.back() == '-')) {
        sign = axis.back();
        axis.pop_back();
    }
    if (same(axis, "lefttrigger")) {
        v.text = pick("LT", "L2", "ZL");
        return v;
    }
    if (same(axis, "righttrigger")) {
        v.text = pick("RT", "R2", "ZR");
        return v;
    }
    const bool left_stick = same(axis, "leftx") || same(axis, "lefty");
    const bool right_stick = same(axis, "rightx") || same(axis, "righty");
    if ((left_stick || right_stick) && sign) {
        const bool vertical = axis.back() == 'y' || axis.back() == 'Y';
        const int dir = vertical ? (sign == '-' ? 0 : 1) : (sign == '-' ? 2 : 3);
        v.text = left_stick ? "LS" : "RS";
        v.caption = kArrows[dir];
        return v;
    }
    v.kind = InputView::Kind::Text;
    v.caption = input;
    return v;
}

// An input in words, for messages: the key's name, or the button as the icons show it.
std::string input_label(const std::string& input, bool gamepad) {
    if (!gamepad) return key_label(input);
    const Family family = family_of(connected_pad());
    const InputView v = input_view(input, true, family);
    switch (v.kind) {
        case InputView::Kind::Face: {
            static const char* const kXbox[] = {"A", "B", "X", "Y"};
            static const char* const kNintendo[] = {"B", "A", "Y", "X"};
            if (family == Family::PlayStation) {
                const char* const ps[] = {L("Cross"), L("Circle"), L("Square"), L("Triangle")};
                return ps[v.position];
            }
            return family == Family::Nintendo ? kNintendo[v.position] : kXbox[v.position];
        }
        case InputView::Kind::Dpad: return std::string(L("D-pad ")) + kArrows[v.position];
        case InputView::Kind::Pill: return v.caption.empty() ? v.text : v.text + " " + v.caption;
        default: return v.caption;
    }
}

// The width of a binding chip's content and drawing it from x on the line cy.
float caption_width(const std::string& caption) {
    return text_size(has_arrow(caption.c_str()) ? g_fonts.label : g_fonts.label, 12.5f, caption.c_str()).x;
}
float view_width(const InputView& v) {
    float w = 0;
    switch (v.kind) {
        case InputView::Kind::Key: w = key_width(v.text.c_str()); break;
        case InputView::Kind::Face:
        case InputView::Kind::Dpad: w = U(22); break;
        case InputView::Kind::Pill: w = pill_width(v.text.c_str()); break;
        case InputView::Kind::Text: break;
    }
    if (!v.caption.empty()) w += (w > 0 ? U(6) : 0) + caption_width(v.caption);
    return w;
}
void draw_view(ImDrawList* dl, float x, float cy, const InputView& v, Family family, ImU32 ink) {
    switch (v.kind) {
        case InputView::Kind::Key: x += draw_key(dl, x, cy, v.text.c_str()) + U(6); break;
        case InputView::Kind::Face: draw_face(dl, ImVec2(x + U(11), cy), family, v.position); x += U(22) + U(6); break;
        case InputView::Kind::Dpad: draw_dpad(dl, ImVec2(x + U(11), cy), v.position); x += U(22) + U(6); break;
        case InputView::Kind::Pill: x += draw_pill(dl, x, cy, v.text.c_str()) + U(6); break;
        case InputView::Kind::Text: break;
    }
    if (!v.caption.empty()) {
        const ImVec2 ts = text_size(g_fonts.label, 12.5f, v.caption.c_str());
        text_at(dl, g_fonts.label, 12.5f, ImVec2(x, cy - ts.y / 2), ink, v.caption.c_str());
    }
}

// ===========================================================================================
// Bindings and their capture
// ===========================================================================================

// An input action of the [keyboard] and [gamepad] sections.
struct Action {
    const char* key;  // its .ini key
    const char* en;   // its name, in English (French from the catalogue)
    const char* name() const { return L(en); }
};

const Action kDsButtons[] = {  // ui_lang: en=2
    {"A", "A"}, {"B", "B"}, {"X", "X"}, {"Y", "Y"}, {"L", "L"}, {"R", "R"},
    {"START", "Start"}, {"SELECT", "Select"}, {"UP", "Up"}, {"DOWN", "Down"},
    {"LEFT", "Left"}, {"RIGHT", "Right"},
};
const Action kPlayShortcuts[] = {  // ui_lang: en=2
    {"menu", "Pause menu"},
    {"pause", "Pause"},
    {"fast_forward", "Fast-forward (hold)"},
    {"fast_forward_toggle", "Fast-forward (toggle)"},
    {"turbo", "Auto-A (hold)"},
    {"turbo_toggle", "Auto-A (toggle)"},
    {"rewind", "Rewind (hold)"},
};
const Action kSaveShortcuts[] = {  // ui_lang: en=2
    {"save_state", "Quick save"},
    {"load_state", "Quick load"},
    {"state_slot_prev", "Previous slot"},
    {"state_slot_next", "Next slot"},
};
const Action kScreenShortcuts[] = {  // ui_lang: en=2
    {"fullscreen", "Fullscreen"},
    {"swap_screens", "Swap the screens"},
    {"screenshot", "Screenshot"},
    {"photo_mode", "Photo mode"},
    {"goal_replay", "Watch the last goal again"},
    {"debug_dump", "Report a problem"},
};
// Online only (IE1): the multiplayer shortcuts, listed in the online menu's Controls page. They
// may share an input with the solo shortcuts that do nothing online (fast forward on Tab...).
const Action kOnlineShortcuts[] = {  // ui_lang: en=2
    {"online_players", "Players here (hold)"},
    {"online_chat", "Chat"},
    {"online_friends", "Friends"},
};
// The gamepad stylus (host.cpp): the stylus down at the cursor while held, and a short touch.
// What the port's own shortcuts do, one sentence each under their name (the launcher's
// Settings > Controls says the same, settings.binder.help).
const Action kShortcutHelp[] = {  // ui_lang: en=2
    {"fast_forward", "Runs the game several times faster while held (the speed is on the Game page)."},
    {"fast_forward_toggle", "Switches fast-forward on or off."},
    {"turbo", "Presses A over and over while held, to go through dialogue quickly."},
    {"turbo_toggle", "Switches Auto-A on or off."},
    {"rewind", "Goes back in time while held, a few seconds at most."},
    {"save_state", "Keeps the game exactly as it is in the chosen slot; the game's own save is not touched."},
    {"load_state", "Brings back the game kept in the chosen slot."},
    {"pause", "Freezes the game without opening the menu."},
    {"photo_mode", "Stops the game: move the camera around the 3D scene and save the picture."},
    {"goal_replay", "In a match, plays the last goal again in slow motion, then goes back to the match."},
    {"debug_dump", "Writes a report of the game's state, to join to a bug report."},
    {"online_players", "Shows the players around you while held."},
    {"online_chat", "Opens the chat line: Enter sends, Tab changes the channel, Escape closes it."},
    {"online_friends", "Opens the online menu on your friends."},
};

const char* shortcut_help(const char* key) {
    for (const Action& h : kShortcutHelp) {
        if (std::strcmp(h.key, key) == 0) return h.name();
    }
    return nullptr;
}

const Action kStylusActions[] = {  // ui_lang: en=2
    {"touch", "Touch (hold)"},
    {"touch_tap", "Tap"},
};

// The binding waiting for an input. The input arrives as an event, between frames.
struct PendingBinding {
    bool active = false;
    bool gamepad = false;
    std::string key;
    int index = -1;  // the input replaced, -1 to add one
    std::string notice;  // what the last binding took from another action
};
PendingBinding g_pending;

const char* binding_section(bool gamepad) { return gamepad ? "gamepad" : "keyboard"; }

std::string input_label(const std::string& input, bool gamepad);

bool online_hidden_shortcut(const char* key);  // below, with the Controls page

bool online_only_shortcut(const char* key) {
    for (const Action& a : kOnlineShortcuts) {
        if (std::strcmp(a.key, key) == 0) return true;
    }
    return false;
}

bool photo_shortcut(const char* key) { return std::strcmp(key, "photo_mode") == 0 || std::strcmp(key, "goal_replay") == 0; }

// An online shortcut and a solo shortcut that does nothing online never act together: they may
// keep the same input (Tab: fast forward in Solo, the players online).
bool can_share_input(const char* a, const char* b) {
    const auto off = [](const char* key) { return !g_session.options.photo_available && photo_shortcut(key); };
    if (off(a) || off(b)) return true;  // it does nothing, and is not shown
    return (online_only_shortcut(a) && online_hidden_shortcut(b)) || (online_hidden_shortcut(a) && online_only_shortcut(b));
}

// A, B, X or Y placed by hand: they no longer follow the letters of the gamepad plugged in.
void placed_by_hand(bool gamepad, const std::string& key) {
    if (gamepad && key.size() == 1 && std::strchr("ABXY", key[0])) store("gamepad", "by_label", "false");
}

// The input goes to the action waiting for it. An input is on one action only: when another
// action has it, that action gets the input it replaces (a swap), or loses it when the input
// was added (the launcher's binder does the same).
void finish_binding(const std::string& input) {
    g_pending.active = false;
    g_pending.notice.clear();
    if (g_pending.gamepad) lock_gamepad_keys();
    if (!g_session.config) return;
    const char* section_name = binding_section(g_pending.gamepad);
    std::vector<std::string> items = list_items(get(section_name, g_pending.key.c_str()));
    std::string replaced;
    if (g_pending.index >= 0 && g_pending.index < int(items.size())) {
        replaced = items[size_t(g_pending.index)];
        items[size_t(g_pending.index)] = input;
    } else {
        items.push_back(input);
    }
    if (same(replaced, input.c_str())) replaced.clear();
    auto take_from = [&](const Action* actions, size_t count) {
        for (size_t a = 0; a < count; a++) {
            if (same(g_pending.key, actions[a].key)) continue;
            if (can_share_input(g_pending.key.c_str(), actions[a].key)) continue;
            std::vector<std::string> other = list_items(get(section_name, actions[a].key));
            bool had = false;
            std::vector<std::string> rest;
            for (const std::string& item : other) {
                if (!same(item, input.c_str())) rest.push_back(item);
                else if (!had && !replaced.empty()) rest.push_back(replaced);
                had |= same(item, input.c_str());
            }
            if (!had) continue;
            store(section_name, actions[a].key, join_items(rest));
            g_pending.notice = input_label(input, g_pending.gamepad) + L(" was on ") + actions[a].name() +
                               (replaced.empty() ? std::string(L(": removed there."))
                                                 : L(": it gets ") + input_label(replaced, g_pending.gamepad) + ".");
        }
    };
    take_from(kDsButtons, std::size(kDsButtons));
    take_from(kPlayShortcuts, std::size(kPlayShortcuts));
    take_from(kSaveShortcuts, std::size(kSaveShortcuts));
    take_from(kScreenShortcuts, std::size(kScreenShortcuts));
    take_from(kStylusActions, std::size(kStylusActions));
    take_from(kOnlineShortcuts, std::size(kOnlineShortcuts));
    // The same input only once.
    std::vector<std::string> unique;
    for (const std::string& item : items) {
        bool seen = false;
        for (const std::string& kept : unique) seen |= same(kept, item.c_str());
        if (!seen) unique.push_back(item);
    }
    store(section_name, g_pending.key.c_str(), join_items(unique));
    placed_by_hand(g_pending.gamepad, g_pending.key);
}

void set_keys_by_position(bool on) {
    if (!g_session.config || on == keys_by_position()) return;
    auto rename = [on](const Action* actions, size_t count) {
        for (size_t a = 0; a < count; a++) {
            std::vector<std::string> items = list_items(get("keyboard", actions[a].key));
            for (std::string& item : items) {
                if (on) {  // printed name -> place
                    const SDL_Keycode key = SDL_GetKeyFromName(item.c_str());
                    SDL_Scancode place = key != SDLK_UNKNOWN ? SDL_GetScancodeFromKey(key, nullptr) : SDL_SCANCODE_UNKNOWN;
                    if (place == SDL_SCANCODE_UNKNOWN) place = SDL_GetScancodeFromName(item.c_str());
                    if (place != SDL_SCANCODE_UNKNOWN) item = SDL_GetScancodeName(place);
                } else {  // place -> printed name
                    const SDL_Scancode place = SDL_GetScancodeFromName(item.c_str());
                    const char* printed = place != SDL_SCANCODE_UNKNOWN
                                              ? SDL_GetKeyName(SDL_GetKeyFromScancode(place, SDL_KMOD_NONE, false))
                                              : "";
                    if (printed && *printed) item = printed;
                }
            }
            g_session.config->set("keyboard", actions[a].key, join_items(items));
        }
    };
    rename(kDsButtons, std::size(kDsButtons));
    rename(kPlayShortcuts, std::size(kPlayShortcuts));
    rename(kSaveShortcuts, std::size(kSaveShortcuts));
    rename(kScreenShortcuts, std::size(kScreenShortcuts));
    rename(kStylusActions, std::size(kStylusActions));
    store("keyboard", "by_position", on ? "true" : "false");
}

// ===========================================================================================
// Pages
// ===========================================================================================

enum class Page { States, Photo, Caller, Game, Display, Sound, Controls, Accessibility, Mods };

struct PanelState {
    Page page = Page::States;
    size_t caller_page = 0;     // which of SettingsOptions::extra_pages, for Page::Caller
    std::string mod;            // the mod whose options the Mods page shows ("": the list)
    bool gamepad_view = false;  // the Controls page lists the gamepad bindings, else the keyboard's
    bool view_chosen = false;   // gamepad_view was picked by the player (else: a gamepad is connected)
    bool show_benchmark = false;  // the Display page unfolds and scrolls to the speed test
    bool focus_page = false;    // right from the left column, or LB / RB: focus the page's first item
    std::string ds_chosen = "A";  // DS button highlighted in the Controls diagram
};
PanelState g_panel;

// --- Display ---------------------------------------------------------------------------------

struct GraphicsApi {
    const char* value;
    const char* label;
};

const char* times(int n) {
    static const char* const kTimes[] = {"", "×1", "×2", "×3", "×4", "×5",
                                         "×6", "×7", "×8", "×9", "×10"};
    return n >= 1 && n <= 10 ? kTimes[n] : "";
}

// The 3D resolution's choices, named by the size they draw each screen at: the 3D is drawn at
// a whole multiple of the DS's 256 x 192 per screen (gpu3d_set_scale), so x4 gives
// 1024 x 768. The first is the DS's own size, named so; the multiple follows in small text
// (kSubLabel). The launcher shows the same names (src/lib/scale.ts).
// Auto first, with the scale it has chosen in small when it is the one in use.
std::string resolution_name(int n) {
    if (n == 1) return std::string(L("DS original")) + kSubLabel + times(1);
    return std::to_string(256 * n) + " × " + std::to_string(192 * n) + kSubLabel + times(n);
}
constexpr int kMax3dScale = 8;  // what the menu and the launcher offer, in every game

// Whether the window runs on SDL_GPU this session (Vulkan, Direct3D 12 or Metal): what edge smoothing and the 3D
// drawn by the graphics card need (host.cpp, shader_code).
bool on_sdl_gpu() { return g_session.options.active_renderer.rfind("SDL_GPU", 0) == 0; }

// Edge smoothing: one list over two settings. SMAA works on the finished picture ([video] post_aa); Strong is the 3D
// drawn finer than shown, then averaged ([video] supersampling), which only the graphics card does. A supersampling
// of 3 or 4 set by hand in the file counts as Strong.
void edges_row(bool on_gpu, bool gpu_3d) {
    const bool strong = gpu_3d && !same(get("video", "supersampling"), "off");
    const bool smaa = on_gpu && same(get("video", "post_aa"), "smaa");
    std::vector<std::string> labels = {L("Off"), "SMAA"};
    if (gpu_3d) labels.push_back(L("Strong"));
    const char* desc = !on_gpu  ? L("Needs Direct3D 12 or Vulkan: choose one in Renderer, then start the game again.")
                       : gpu_3d ? L("Softens the jagged edges of the 3D; Strong does it best and asks the most of the graphics card.")
                                : L("Softens the jagged edges of the 3D.");
    const int now = strong ? 2 : smaa ? 1 : 0;
    const int pressed = list_row(L("Edge smoothing"), desc, "edges", labels, now, !on_gpu);
    if (pressed < 0 || pressed == now) return;
    if (gpu_3d) store("video", "supersampling", pressed == 2 ? "2" : "off");
    store("video", "post_aa", pressed == 1 ? "smaa" : "off");
}

// It works on the enlarged 3D: at the DS's own size it does nothing.
void textures_row(bool ds_3d) {
    toggle_row(L("Texture smoothing"),
               ds_3d ? L("Needs a 3D resolution above DS original.")
                     : L("Blends the pixels of the faces, shirts and grounds of the 3D instead of showing them."),
               "video", "smooth_textures", ds_3d);
}

// The pictures drawn again.
void hd_textures_row(bool cannot_all) {
    const bool was = get_bool("video", "hd_textures");
    toggle_row(L("HD textures"),
               was && cannot_all ? L("Leaves out the menus and icons of the screen that shows 3D while the graphics card draws it.")
                                 : L("Draws the pictures and textures again with smooth outlines. They are guessed: small faces change."),
               "video", "hd_textures");
    // They are drawn with the 3D: at twice the DS's size there is no room for smooth outlines.
    if (!was && get_bool("video", "hd_textures") && !same(get("video", "resolution_3d"), "auto") && g_session.config->get_int("video", "resolution_3d", 1, 10) <= 2)
        store("video", "resolution_3d", "auto");
}

// What the screen adds to the picture.
void filter_row() {
    const bool hd = get_bool("video", "hd_textures");
    choice_row(L("Screen filter"), hd ? L("Not used while HD textures is on.") : L("Pixels shows the DS's own, DS grid adds the lines of its screen."),
               "video", "filter", {"nearest", "lcd"}, {L("Pixels"), L("DS grid")}, hd, 0);
}

// How many pictures a second: one list over [video] interpolate_3d (pictures between those of the 3D, which it only
// makes above the DS's own size) and fps_cap.
void frame_rate_row(int scale) {
    const std::string cap = get("video", "fps_cap");
    const int now = same(cap, "30") ? 2 : !get_bool("video", "interpolate_3d") || scale == 1 ? 0 : 1;
    const int pressed = list_row(L("Frame rate limit"),
        L("Unlimited: the 3D moves as smoothly as your PC can, which works harder. 30 at most: for tools such as Lossless Scaling."),
        "frame_rate", {L("DS original"), L("Unlimited"), L("30 at most")}, now);
    if (pressed < 0) return;
    const bool smooth = pressed == 1;
    if (smooth && scale == 1) store("video", "resolution_3d", "2");
    store("video", "interpolate_3d", smooth ? "true" : "false");
    store("video", "fps_cap", pressed == 2 ? "30" : smooth ? "unlimited" : "60");
}

// The counter over the game (fps_counter).
void show_fps_row() {
    toggle_row(L("Show the FPS"), L("The pictures per second, in the top left corner while you play."), "video", "show_fps");
}

// What the game's text is written in. The phone's layout keeps the game's letters.
void font_row() {
    if (same(get("video", "layout"), "phone")) return;
    const bool was_ds = same(get("video", "text_font"), "ds");
    choice_row(L("Game font"), L("Original: the game's own letters, pixel for pixel as on the DS. Barlow: this menu's font, sharp at your screen's resolution."),
               "video", "text_font", {"ds", "modern"}, {L("Original"), "Barlow"}, false, 0);
    // Many letters are drawn with the 3D: at the DS's own size they stay its pixels.
    if (was_ds && !same(get("video", "text_font"), "ds") && config_3d_scale(*g_session.config, kMax3dScale) == 1) store("video", "resolution_3d", "auto");
}

// [video] theme and game_menus: the look of our menus, and where they show. An upright phone keeps the game's screens.
void theme_rows() {
    if (!g_session.options.pages || (!g_session.options.themes && same(get("video", "layout"), "phone"))) return;
    section(L("APPEARANCE"));
    if (!g_session.options.themes) {  // the others are kept in the code, out of the list
        list_row(L("Theme"), L("The look of the launcher and of this menu."), "theme", {"Inazuma"}, 0);
        list_row(L("Game menus"), L("The menu of the game itself."), "game_menus", {L("DS original")}, 0);
        return;
    }
    choice_row(L("Theme"), L("The look of the launcher, of this menu and of the modern menus."),
               "video", "theme", {"inazuma", "arcade", "victory_dark", "victory_light"}, {"Inazuma", "Arcade", "Victory Dark", "Victory Light"}, false, 0);
    choice_row(L("Game menus"), L("DS original: the console's own screens. Modern: the menu, its pages, the shops and the save, in your theme. The other screens stay the DS's."),
               "video", "game_menus", {"original", "modern"}, {L("DS original"), L("Modern menus")}, false, 0);
}

// The 3D drawn by the graphics card (docs/graphics/NATIVE-3D.md): asked for, and possible.
bool gpu_draws_3d() {
    return on_sdl_gpu() && same(get("video", "renderer"), "gpu") && !(g_session.options.native_3d_refused && g_session.options.native_3d_refused());
}

int scale_3d() { return config_3d_scale(*g_session.config, kMax3dScale); }

// How well the picture is drawn, beside its preview (preview_panel).
void quality_rows() {
    section(L("QUALITY"));
    // The same sizes in every game, and the one in use (5 and 7 only come from the file).
    const int auto_3d = g_session.options.auto_3d_scale ? g_session.options.auto_3d_scale() : 0;
    const int scale = scale_3d();
    std::vector<const char*> sizes = {"auto"};
    std::vector<std::string> names = {auto_3d > 0 ? std::string(L("Auto")) + kSubLabel + times(auto_3d) : std::string(L("Auto"))};
    for (const char* size : {"1", "2", "3", "4", "5", "6", "7", "8"}) {
        const int n = std::atoi(size);
        if (n != scale && (n == 5 || n == 7)) continue;
        sizes.push_back(size);
        names.push_back(resolution_name(n));
    }
    choice_row(L("3D resolution"),
               L("How sharp the 3D is. A larger size asks more of your PC; Auto takes the largest one it keeps at full speed."),
               "video", "resolution_3d", sizes, names);
    edges_row(on_sdl_gpu(), gpu_draws_3d());
    textures_row(scale == 1);
    hd_textures_row(gpu_draws_3d());
}

// What it shows.
void picture_rows() {
    section(L("PICTURE"));
    opt(L("Camera zoom"), L("In the towns: under 100 shows more of the place, over 100 comes closer. 100 is the game's own view. Seen once this menu is closed."),
        U(kSliderW), U(20), [&] {
            int zoom = g_session.config->get_int("video", "camera_zoom", 60, 120);
            if (slider("##camera_zoom", zoom, 60, 120, 5, " %")) store("video", "camera_zoom", std::to_string(zoom));
        });
    font_row();
    filter_row();
}

void smoothness_rows() {
    section(L("SMOOTHNESS"));
    frame_rate_row(scale_3d());
#ifndef __ANDROID__
    choice_row(L("Vsync"),
               L("Shows each frame in step with the screen, so the picture neither judders nor tears while it scrolls. Auto turns it on for 60 Hz screens, where the game then follows the screen's pace."),
               "video", "vsync", {"auto", "on", "off"}, {L("Auto"), L("On"), L("Off")});
#endif
    show_fps_row();
}

// Which screens, where and how large.
void screens_rows() {
    const std::string layout = get("video", "layout");
    // Auto: the shape it picked for this display (host.cpp auto_widescreen).
    const bool auto_wide = same(get("video", "widescreen"), "auto");
    const std::string widescreen = auto_wide && g_session.options.widescreen_shape ? g_session.options.widescreen_shape()
                                                                                  : get("video", "widescreen");
    const bool pip = same(widescreen, "16:10") || same(widescreen, "16:9") || same(widescreen, "21:9");
    const bool second_win = get_bool("video", "second_window") && !same(layout, "phone");
    const bool scaled = !pip && !second_win && (same(layout, "stacked") || same(layout, "side-by-side"));
    section(L("WINDOW"), true);
#ifdef __ANDROID__
    // A phone: always full screen, no mouse for the small screen of Widescreen. Phone puts both
    // screens on it with the touch controls (host.cpp, touch_pad.h).
    choice_row(L("Screen layout"),
               L("Phone fits both DS screens on the phone with the touch controls; the others are the PC layouts."),
               "video", "layout", {"phone", "stacked", "side-by-side", "single"},
               {L("Phone"), L("Stacked (DS)"), L("Side by side"), L("Single screen")});
    if (same(layout, "phone")) {
        choice_row(L("Screen arrangement"),
                   L("Auto puts the screens one above the other, and side by side when the phone lies flat without the touch controls (a controller is connected). The button with two squares switches during the game."),
                   "video", "phone_screens", {"auto", "stacked", "side-by-side"},
                   {L("Auto"), L("Stacked (DS)"), L("Side by side")});
    }
    toggle_row(L("Swap the screens"), L("The top and bottom screens trade places."), "video", "swap_screens");
    section(L("TOUCH CONTROLS"));
    choice_row(L("Touch controls"),
               L("The buttons drawn on the screen. Auto shows them while no controller is connected."),
               "touch", "controls", {"auto", "on", "off"}, {L("Auto"), L("On"), L("Off")});
    opt(L("Opacity"), L("How visible the touch controls are."), U(kSliderW), U(20), [] {
        int value = g_session.config->get_int("touch", "opacity", 10, 100);
        if (slider("##touch_opacity", value, 10, 100, 5, " %")) store("touch", "opacity", std::to_string(value));
    });
    opt(L("Size"), L("The size of the touch controls."), U(kSliderW), U(20), [] {
        int value = g_session.config->get_int("touch", "size", 50, 200);
        if (slider("##touch_size", value, 50, 200, 5, " %")) store("touch", "size", std::to_string(value));
    });
    opt(L("Hide after"),
        L("The touch controls fade out after this many seconds without a touch and come back at the next touch; 0 keeps them shown. The button with the eye hides them by hand."),
        U(kSliderW), U(20), [] {
            int value = g_session.config->get_int("touch", "autohide", 0, 60);
            if (slider("##touch_autohide", value, 0, 60, 1, " s")) store("touch", "autohide", std::to_string(value));
        });
    if (g_session.options.trials && same(layout, "phone"))
        toggle_row(L("Left-handed controls"), L("Moves movement controls to the right and action buttons to the left. Screens and stylus stay unchanged."),
                   "touch", "left_handed", get("touch","controls") == "off");
    if (g_session.options.trials && android_haptic::available())
        toggle_row(L("Haptic feedback"), L("A short system vibration for a touch control press. None for the stylus or a held control."),
                   "touch", "haptic", get("touch","controls") == "off");
    tip(L("Touch the bottom screen to use it as the stylus. The button with three bars opens the menu; Back does too."));
    if (false) {
#endif
    toggle_row(L("Fullscreen"), L("Play in a window or on the whole screen. F11 switches during the game."), "video", "fullscreen");
    std::string wide_desc = L("One screen large with the other small over it and the 3D widened to the screen's shape (experimental: menus stay 4:3); Auto picks 16:10, 16:9, 21:9 or Off from your screen's shape.");
    if (auto_wide) wide_desc += std::string(" ") + L("In use: ") + (pip ? widescreen : std::string(L("Off")));
    choice_row(L("Widescreen"), wide_desc.c_str(), "video", "widescreen", {"auto", "16:10", "16:9", "21:9", "off"},
               {L("Auto"), "16:10", "16:9", "21:9", L("Off")});
    // The small screen has no setting here: the player puts it where they want with the mouse in the game (host.cpp,
    // remembered in pip_spot and pip_size). By itself it goes away from what is worth seeing.
    if (pip && !second_win) tip(L("In widescreen mode, hold the right click to place the small screen where you want, use the wheel over it to change its size, and double right-click to put it back at its default place and size."));
    toggle_row(L("Second window"),
               L("Opens the top screen in a separate window you can move to another monitor; closing it goes back to one window."),
               "video", "second_window");
    if (!pip && !second_win) {
        choice_row(L("Screen layout"),
                   L("How the two DS screens share the window when Widescreen is off: Stacked as on the DS, Hybrid with the bottom screen large beside both small ones."),
                   "video", "layout", {"stacked", "side-by-side", "single", "hybrid"},
                   {L("Stacked (DS)"), L("Side by side"), L("Single screen"), L("Hybrid")});
    }
    toggle_row(L("Swap the screens"),
               L("The top and bottom screens trade places (F4 during the game)."),
               "video", "swap_screens");
    if (second_win) {
        toggle_row(L("Pixel-perfect scaling"),
                   L("Enlarges only by whole multiples so every pixel has the same size; black bands fill the rest."), "video",
                   "integer_scale");
    } else if (scaled) {
        choice_row(L("Window size"),
                   L("The window's size in multiples of the DS screens: ×2 is twice their size."), "video",
                   "window_scale", {"1", "2", "3", "4"}, {times(1), times(2), times(3), times(4)});
        toggle_row(L("Pixel-perfect scaling"),
                   L("Enlarges only by whole multiples so every pixel has the same size; black bands fill the rest."), "video",
                   "integer_scale");
    }

#ifdef __ANDROID__
    }
#endif
}

// The test of the 3D resolutions, as in Inazuma Eleven 3: a minute of play, then what it recommends.
void benchmark_row(PauseAction& action) {
    if (!g_session.options.benchmark_status) return;
    const SettingsOptions::BenchmarkUi bench = g_session.options.benchmark_status();
    if (!bench.available) return;
    if (bench.running) {
        char desc[256];
        const int pct = int(std::lround(std::clamp(bench.progress, 0.0f, 1.0f) * 100.0f));
        if (bench.in_warmup) {
            std::snprintf(desc, sizeof desc,
                          L("Measuring ×%d (%d/%d): warming up (%d%%). Resume the game to continue."),
                          bench.current_scale, bench.phase_index, bench.total_phases, pct);
        } else {
            std::snprintf(desc, sizeof desc,
                          L("Measuring ×%d (%d/%d): %d%%. Resume the game to continue."),
                          bench.current_scale, bench.phase_index, bench.total_phases, pct);
        }
        const char* stop_label = L("Stop");
        const float stop_w = sk_width(stop_label, nullptr, SkSize::Sm);
        opt(L("Performance benchmark"), desc, stop_w, U(30), [&] {
            if (sk(stop_label, nullptr, Tone::Red, SkSize::Sm, 0, false, "##bench_stop") &&
                g_session.options.benchmark_stop) {
                g_session.options.benchmark_stop();
            }
        });
    } else if (bench.completed && bench.recommended_scale >= 1) {
        char desc[320];
        if (bench.limited_3d) {
            std::snprintf(desc, sizeof desc,
                          L("Recommended 3D resolution: ×%d (no 3D frames observed: run during a 3D scene for full accuracy)."),
                          bench.recommended_scale);
        } else {
            std::snprintf(desc, sizeof desc,
                          L("Recommended 3D resolution: ×%d (average %.1f ms, p95 %.1f ms)."),
                          bench.recommended_scale, bench.recommended_mean_ms, bench.recommended_p95_ms);
        }
        char apply_label[64];
        std::snprintf(apply_label, sizeof apply_label, L("Apply ×%d"), bench.recommended_scale);
        const char* rerun_label = L("Run again");
        const float apply_w = sk_width(apply_label, "check", SkSize::Sm);
        const float rerun_w = sk_width(rerun_label, "refresh", SkSize::Sm);
        const float gap = U(8);
        const std::string rec_str = std::to_string(bench.recommended_scale);
        const bool already_applied = same(get("video", "resolution_3d"), rec_str.c_str());
        opt(L("Performance benchmark"), desc, apply_w + gap + rerun_w, U(30), [&] {
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            if (sk(apply_label, "check", already_applied ? Tone::Glass : Tone::On, SkSize::Sm, 0, false, "##bench_apply")) {
                store("video", "resolution_3d", rec_str);
                if (g_session.options.benchmark_applied) g_session.options.benchmark_applied(bench.recommended_scale);
            }
            ImGui::SetCursorScreenPos(ImVec2(pos.x + apply_w + gap, pos.y));
            if (sk(rerun_label, "refresh", Tone::Glass, SkSize::Sm, 0, false, "##bench_rerun") &&
                g_session.options.benchmark_start) {
                g_session.options.benchmark_start();
                action = PauseAction::Resume;
            }
        });
    } else {
        const char* run_label = L("Run benchmark");
        const float run_w = sk_width(run_label, "play", SkSize::Sm);
        opt(L("Performance benchmark"),
            L("Measures 3D resolutions from ×1 to ×4 over about a minute during gameplay and recommends the highest smooth setting for your PC."),
            run_w, U(30), [&] {
                if (sk(run_label, "play", Tone::Glass, SkSize::Sm, 0, false, "##bench_start") &&
                    g_session.options.benchmark_start) {
                    g_session.options.benchmark_start();
                    action = PauseAction::Resume;
                }
            });
    }
}

// What most players never need.
void advanced_rows(PauseAction& action) {
    static bool open = std::getenv("NTR_UI_ADVANCED") != nullptr;  // for the captures
    if (g_panel.show_benchmark) open = true;
    if (!fold(L("ADVANCED"), open)) return;
    // The graphics APIs offered.
    std::vector<GraphicsApi> apis = {{"auto", L("Auto")}};
#ifdef _WIN32
    apis.push_back({"d3d11", "Direct3D 11"});
    apis.push_back({"d3d12", "Direct3D 12"});
#endif
#ifdef __APPLE__
    apis.push_back({"metal", "Metal"});
#endif
    apis.push_back({"vulkan", "Vulkan"});
#ifdef __ANDROID__
    apis.push_back({"opengl", "OpenGL ES"});
#else
    apis.push_back({"opengl", "OpenGL"});
#endif
    std::vector<const char*> values;
    std::vector<std::string> labels;
    for (const GraphicsApi& a : apis) {
        values.push_back(a.value);
        labels.push_back(a.label);
    }
    const std::string& active = g_session.options.active_renderer;
    std::string api_desc = L("How the game shows its picture through your graphics card; Auto picks Direct3D 12 or Vulkan when it can. Used when the game starts.");
    if (!active.empty()) api_desc += std::string(" ") + L("In use: ") + active;
    choice_row(L("Renderer"), api_desc.c_str(), "video", "api", values, labels);
    // What draws the 3D (docs/graphics/NATIVE-3D.md).
    const bool on_gpu = on_sdl_gpu(), refused = on_gpu && same(get("video", "renderer"), "gpu") && !gpu_draws_3d();
    choice_row(L("3D drawn by"),
               !on_gpu   ? L("Needs Direct3D 12 or Vulkan: choose one in Renderer, then start the game again.")
               : refused ? L("Your graphics card or its driver could not do it: the processor draws the 3D. The game's log says why.")
                         : L("Both draw the same picture: the processor works on every PC, the graphics card keeps the large sizes smooth (being tested)."),
               "video", "renderer", {"software", "gpu"}, {L("Processor"), L("Graphics card (test)")}, !on_gpu);
    benchmark_row(action);
    if (std::exchange(g_panel.show_benchmark, false)) ImGui::SetScrollHereY(1.0f);
    if (g_session.options.test_3d) {
        const char* start = L("Run the test");
        opt(L("3D test"),
            L("To do in a scene with 3D (a town, a match): draws it with the processor and with the graphics card, and notes the times and the differences. The game stands still for some fifteen seconds, then keep playing for ten. The result is copied, ready to paste in a message, and kept in a file."),
            sk_width(start, "play", SkSize::Sm), U(30), [&] {
                if (sk(start, "play", Tone::Glass, SkSize::Sm, 0, false, "##test_3d")) {
                    g_session.options.test_3d();
                    action = PauseAction::Resume;
                }
            });
    }
}

void display_page(PauseAction& action) {
    screens_rows();
    quality_rows();
    picture_rows();
    smoothness_rows();
    theme_rows();
    advanced_rows(action);
}

// The game's own two settings, which its menu has in « Paramètres »: one side changes the other. They are in its save, whose
// values are left as they are.
bool hold_b_known() { return g_session.options.game_settings.known && g_session.options.game_settings_changed; }

void game_setting_row(const char* id, const char* name, const char* desc, bool GameSettings::*value, const char* off, const char* on) {
    GameSettings now = g_session.options.game_settings;
    const int pressed = list_row(name, desc, id, {off, on}, now.*value ? 1 : 0);
    if (pressed < 0) return;
    now.*value = pressed == 1;
    g_session.options.game_settings_changed(now);
}

void hold_b_row() {
    game_setting_row("b_button", L("Hold B to"), L("Without B, you do the other one. The game's own setting, the same as in its menu."),
                     &GameSettings::b_walks, L("Run"), L("Walk"));
}

// --- Sound -----------------------------------------------------------------------------------

// The volume, with the button that cuts the sound beside it.
void volume_row() {
    const bool muted = get_bool("audio", "mute");
    const float button = U(38), gap = U(12);
    opt(L("Main volume"), muted ? L("The sound is muted.") : L("The game's volume, from 0 (silent) to 100."), button + gap + U(kSliderW), U(30), [&] {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (sk("", "speaker", muted ? Tone::Red : Tone::Glass, SkSize::Sm, button, false, "##mute")) store("audio", "mute", muted ? "false" : "true");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", muted ? L("Turn the sound back on") : L("Mute"));
        if (muted) {  // struck out
            const ImVec2 c(at.x + button / 2, at.y + U(15));
            ImGui::GetWindowDrawList()->AddLine(ImVec2(c.x - U(9), c.y - U(9)), ImVec2(c.x + U(9), c.y + U(9)), g_look ? kInk : IM_COL32_WHITE, U(2));
        }
        ImGui::SetCursorScreenPos(ImVec2(at.x + button + gap, at.y + U(5)));
        ImGui::BeginDisabled(muted);
        int volume = g_session.config->get_int("audio", "volume", 0, 100);
        if (slider("##volume", volume, 0, 100, 5, " %")) store("audio", "volume", std::to_string(volume));
        ImGui::EndDisabled();
    });
}

// A level of its own under the main volume.
void level_row(const char* key, const char* name, const char* desc) {
    const bool muted = get_bool("audio", "mute");
    opt(name, desc, U(kSliderW), U(20), [&] {
        ImGui::BeginDisabled(muted);
        int level = g_session.config->get_int("audio", key, 0, 100);
        if (slider((std::string("##") + key).c_str(), level, 0, 100, 5, " %")) store("audio", key, std::to_string(level));
        ImGui::EndDisabled();
    }, muted);
}

void sound_page() {
    section(L("SOUND"), true);
    volume_row();
    level_row("music_volume", L("Music volume"), L("The music alone, under the main volume. 100 is as the game plays it."));
    level_row("effects_volume", L("Sound effects"), L("The effects and the voices, under the main volume. 100 is as the game plays them."));
    if (hold_b_known())
        game_setting_row("listen", L("Audio output"), L("The game's own setting, the same as in its menu. Kept when you save in the game."),
                         &GameSettings::headphones, L("Speakers"), L("Headphones"));
    // [audio] native_reverb has no choice here: the file alone has it.
    const bool ours = get_bool("audio", "native_sound");
    const int pressed = list_row(L("Sound quality"),
        L("DS: the console's sound chip. High quality: the port plays the same notes itself; voices and videos stay the same."), "native_sound",
        {L("DS original"), L("High quality")}, ours ? 1 : 0);
    if (pressed >= 0) store("audio", "native_sound", pressed ? "true" : "false");
    toggle_row(L("Mute in the background"),
               L("No sound while another window is active."), "audio", "mute_unfocused", get_bool("audio", "mute"));
    if (!g_session.options.trials) return;
    choice_row(L("Sound smoothing"),
               L("Off sounds like the DS; Linear and Cubic soften the hiss of high-pitched instruments, which the DS did not do."),
               "audio", "interpolation", {"off", "linear", "cubic"}, {L("Off (DS)"), L("Linear"), L("Cubic")});
}

// --- Controls --------------------------------------------------------------------------------

// The chips of one action: each input (pressing it waits for a new one in its place; Delete,
// the gamepad's X/Square or a right click removes it), then "+" to add one. With `draw`
// false it only measures; returns the width.
float binding_chips(const Action& action, bool gamepad, Family family, bool draw) {
    const char* section_name = binding_section(gamepad);
    const std::vector<std::string> items = list_items(get(section_name, action.key));
    const bool waiting = g_pending.active && g_pending.key == action.key && g_pending.gamepad == gamepad;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    float x = start.x;
    const float h = U(30), pad = U(12), cy = start.y + h / 2;
    const char* wait_text = L("Press a key…");
    // 0 nothing, 1 pressed, 2 removal asked
    auto chip = [&](const char* id, float content_w, bool faint, bool yellow, const std::function<void(float)>& inside) -> int {
        const float w = content_w + pad * 2;
        int result = 0;
        if (draw) {
            ImGui::SetCursorScreenPos(ImVec2(x, start.y));
            const bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h), kNavButton | ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            const bool hovered = ImGui::IsItemHovered();
            const ImVec2 lo(x, start.y), hi(x + w, start.y + h);
            if (g_look) look_field(dl, lo, hi, false, yellow || hovered, faint && !hovered ? 0.55f : 1, U(6));
            const ImU32 bg = yellow ? rgba(255, 211, 77, 0.1f) : faint ? rgba(255, 255, 255, 0.03f) : rgba(6, 16, 44, 0.72f);
            if (!g_look) fill(dl, lo, hi, kSkew, bg, bg, -1, U(3));
            const ImU32 edge = yellow ? kYellow : hovered ? rgba(159, 211, 255, 0.6f) : rgba(120, 190, 255, faint ? 0.2f : 0.28f);
            if (!g_look) outline(dl, lo, hi, kSkew, edge, U(1), -1, U(3));
            focus_ring(dl, lo, hi, kSkew);
            inside(x + pad);
            if (pressed) result = ImGui::IsMouseReleased(ImGuiMouseButton_Right) ? 2 : 1;
            if (ImGui::IsItemFocused() &&
                (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false))) {
                result = 2;
            }
        }
        x += w + U(8);
        return result;
    };
    ImGui::PushID(action.key);
    for (size_t i = 0; i < items.size(); i++) {
        const bool this_one = waiting && g_pending.index == int(i);
        const InputView v = input_view(items[i], gamepad, family);
        const float cw = this_one ? text_size(g_fonts.label, 12.5f, wait_text).x : view_width(v);
        ImGui::PushID(int(i));
        const int r = chip("##chip", cw, false, this_one, [&](float cx) {
            if (this_one) {
                const ImVec2 ts = text_size(g_fonts.label, 12.5f, wait_text);
                text_at(dl, g_fonts.label, 12.5f, ImVec2(cx, cy - ts.y / 2), title_ink(), wait_text);
            } else {
                draw_view(dl, cx, cy, v, family, kSkInk);
            }
        });
        ImGui::PopID();
        if (r == 1) {
            g_pending = {true, gamepad, action.key, int(i), ""};
            for (const Action& ds : kDsButtons) {
                if (same(action.key, ds.key)) g_panel.ds_chosen = ds.key;
            }
        }
        if (r == 2) {
            std::vector<std::string> rest = items;
            rest.erase(rest.begin() + long(i));
            store(section_name, action.key, join_items(rest));
            placed_by_hand(gamepad, action.key);
        }
    }
    const bool adding = waiting && g_pending.index < 0;
    const char* add_text = adding ? wait_text : "+";
    ImFont* add_font = adding ? g_fonts.label : g_fonts.heavy;
    const float add_size = adding ? 12.5f : 17;
    const float add_w = text_size(add_font, add_size, add_text).x;
    if (chip("##add", add_w, true, adding, [&](float cx) {
            const ImVec2 ts = text_size(add_font, add_size, add_text);
            text_at(dl, add_font, add_size, ImVec2(cx, cy - ts.y / 2), adding ? title_ink() : kMute, add_text);
        }) == 1) {
        g_pending = {true, gamepad, action.key, -1, ""};
        for (const Action& ds : kDsButtons) {
            if (same(action.key, ds.key)) g_panel.ds_chosen = ds.key;
        }
    }
    ImGui::PopID();
    return x - start.x - U(8);
}

const Action* find_action(const char* key) {
    for (const Action& a : kDsButtons) {
        if (same(key, a.key)) return &a;
    }
    for (const Action& a : kStylusActions) {
        if (same(key, a.key)) return &a;
    }
    for (const Action& a : kPlayShortcuts) {
        if (same(key, a.key)) return &a;
    }
    for (const Action& a : kSaveShortcuts) {
        if (same(key, a.key)) return &a;
    }
    for (const Action& a : kScreenShortcuts) {
        if (same(key, a.key)) return &a;
    }
    for (const Action& a : kOnlineShortcuts) {
        if (same(key, a.key)) return &a;
    }
    return nullptr;
}

// Measures or draws centred multi-line text inside `max_w`.
float draw_centered_wrapped(ImDrawList* dl, ImFont* font, float px, float cx, float y, float max_w, ImU32 col,
                            const char* text, bool measure_only = false) {
    if (!*text) return 0;
    const std::string lines = in_lines(Hand{font, nullptr, px}, text, std::max(U(40), max_w));
    const float line_h = px * 1.22f;
    float total_h = 0;
    for (size_t at = 0; at <= lines.size();) {
        const size_t end = std::min(lines.find('\n', at), lines.size());
        if (!measure_only && end > at) {
            const char *a = lines.data() + at, *b = lines.data() + end;
            const ImVec2 sz = font->CalcTextSizeA(px, FLT_MAX, 0.0f, a, b);
            dl->AddText(font, px, ImVec2(std::floor(cx - sz.x * 0.5f + 0.5f), std::floor(y + total_h + 0.5f)), col, a, b);
        }
        total_h += line_h;
        at = end + 1;
    }
    return total_h;
}

void rect_vgrad(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float r, ImU32 top_col, ImU32 bot_col,
                ImDrawFlags flags = ImDrawFlags_RoundCornersAll) {
    const int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(lo, hi, top_col, r, flags);
    if (bot_col != top_col) {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), top_col, bot_col);
    }
}

void rect_dgrad(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float r, ImU32 tl_col, ImU32 br_col,
                ImDrawFlags flags = ImDrawFlags_RoundCornersAll) {
    const int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(lo, hi, tl_col, r, flags);
    if (br_col != tl_col) {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, lo, hi, tl_col, br_col);
    }
}

void circle_vgrad(ImDrawList* dl, ImVec2 c, float r, ImU32 top_col, ImU32 bot_col, int segs = 32) {
    const int v0 = dl->VtxBuffer.Size;
    dl->AddCircleFilled(c, r, top_col, segs);
    if (bot_col != top_col) {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r),
                                                      top_col, bot_col);
    }
}

void centered_glyph_text(ImDrawList* dl, ImFont* font, float px, ImVec2 c, ImU32 col, const char* text) {
    ImFontBaked* baked = font->GetFontBaked(px);
    const float scale = px / baked->Size;
    float x = 0.0f, x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
    for (const char* p = text; *p; p++) {
        const ImFontGlyph* g = baked->FindGlyph(ImWchar(static_cast<unsigned char>(*p)));
        if (!g) continue;
        if (g->Visible) {
            x0 = std::min(x0, x + g->X0 * scale);
            x1 = std::max(x1, x + g->X1 * scale);
            y0 = std::min(y0, g->Y0 * scale);
            y1 = std::max(y1, g->Y1 * scale);
        }
        x += g->AdvanceX * scale;
    }
    if (x0 > x1) return;
    const ImVec2 at(std::floor(c.x - (x0 + x1) * 0.5f + 0.5f), std::floor(c.y - (y0 + y1) * 0.5f + 0.5f));
    dl->AddText(font, px, at, col, text);
}

// Visual Nintendo DS clamshell controls binder (mirrors the launcher's Binder.tsx + ds.svg).
// Shown above the DS buttons list on desktop windows wide enough to keep every callout badge
// crisp and non-overlapping; hidden automatically on narrow stacked windows and Android.
void ds_controls_diagram(bool gamepad, Family family) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float avail_w = ImGui::GetContentRegionAvail().x;
#ifdef __ANDROID__
    constexpr bool kIsAndroid = true;
#else
    constexpr bool kIsAndroid = false;
#endif
    const ds_diagram::Layout lay = ds_diagram::compute_layout(avail_w, g_u, origin.x, origin.y + U(6), kIsAndroid);
    if (!lay.visible) return;
    ImFont* const strong = g_look ? g_fonts.bold : g_fonts.heavy;  // a theme does not slant
    const float lean = g_look ? 0 : kSkew;
    const ImU32 pale = g_look ? rgba(234, 241, 255) : kInk, soft = g_look ? rgba(159, 180, 220) : kMute;  // on the console, always dark

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float sc = lay.scale;
    auto pt = [&](float vx, float vy) {
        const ds_diagram::Pt p = lay.map(vx, vy);
        return ImVec2(p.x, p.y);
    };
    auto to_lo = [](const ds_diagram::Rect& r) { return ImVec2(r.x0, r.y0); };
    auto to_hi = [](const ds_diagram::Rect& r) { return ImVec2(r.x1, r.y1); };
    auto s = [&](float v) { return v * sc; };

    // --- 1. Interactive hit regions (pass 1: resolve hover / nav focus / clicks with zero lag) ---
    std::array<bool, ds_diagram::kButtonCount> ctrl_hover{};
    std::array<bool, ds_diagram::kButtonCount> ctrl_nav_focus{};
    std::array<bool, ds_diagram::kButtonCount> ctrl_wait{};
    int hovered_idx = -1;

    ImGui::PushID("ds_diagram");
    // Mouse-only hotspots on the console shell (left out of gamepad/keyboard nav so D-pad walks
    // cleanly through the 12 callout badges in column order, matching Binder.tsx).
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    for (int i = 0; i < ds_diagram::kButtonCount; i++) {
        const ds_diagram::ControlLayout& c = lay.controls[size_t(i)];
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(to_lo(c.hotspot));
        const bool clicked = ImGui::InvisibleButton("##hot", ImVec2(c.hotspot.width(), c.hotspot.height()));
        if (ImGui::IsItemHovered()) {
            ctrl_hover[size_t(i)] = true;
            hovered_idx = i;
        }
        if (clicked) {
            g_panel.ds_chosen = c.key;
            const auto items = list_items(get(binding_section(gamepad), c.key));
            g_pending = {true, gamepad, c.key, items.empty() ? -1 : 0, ""};
        }
        ImGui::PopID();
    }
    ImGui::PopItemFlag();

    // Navigable callout badges in column order: left top-to-bottom (L..RIGHT), right top-to-bottom (R..SELECT).
    // Up and Down stay in their column: rows that overlap a little across the two columns made Down
    // go from A to Left instead of B.
    static int focused_side = 0;  // -1 left, 1 right, 0 none (the last frame's)
    const ImGuiContext& nav = *GImGui;
    const int keep_side = nav.NavMoveScoringItems && (nav.NavMoveDir == ImGuiDir_Up || nav.NavMoveDir == ImGuiDir_Down) ? focused_side : 0;
    focused_side = 0;
    float left = lay.controls[0].badge.cx(), right = left;
    for (const ds_diagram::ControlLayout& c : lay.controls) {
        left = std::min(left, c.badge.cx());
        right = std::max(right, c.badge.cx());
    }
    for (int i = 0; i < ds_diagram::kButtonCount; i++) {
        const ds_diagram::ControlLayout& c = lay.controls[size_t(i)];
        const int side = c.badge.cx() < (left + right) / 2 ? -1 : 1;
        ImGui::PushID(100 + i);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, keep_side != 0 && side != keep_side);
        ImGui::SetCursorScreenPos(to_lo(c.badge));
        const bool clicked = ImGui::InvisibleButton("##badge", ImVec2(c.badge.width(), c.badge.height()), kNavButton);
        ImGui::PopItemFlag();
        if (ImGui::IsItemHovered()) {
            ctrl_hover[size_t(i)] = true;
            hovered_idx = i;
        }
        if (ImGui::IsItemFocused()) {
            focused_side = side;
            g_panel.ds_chosen = c.key;
            if (nav_focused()) ctrl_nav_focus[size_t(i)] = true;
        }
        if (clicked) {
            g_panel.ds_chosen = c.key;
            const auto items = list_items(get(binding_section(gamepad), c.key));
            g_pending = {true, gamepad, c.key, items.empty() ? -1 : 0, ""};
        }
        ImGui::PopID();
    }

    for (int i = 0; i < ds_diagram::kButtonCount; i++) {
        const ds_diagram::ControlLayout& c = lay.controls[size_t(i)];
        ctrl_wait[size_t(i)] = g_pending.active && g_pending.gamepad == gamepad && same(g_pending.key, c.key);
    }
    const bool waiting_now = g_pending.active && g_pending.gamepad == gamepad;
    const float pulse = 0.72f + 0.28f * std::sin(float(ImGui::GetTime()) * 5.5f);

    // --- 2. Vector Nintendo DS clamshell body ---
    auto draw_shell_shadow = [&](const ds_diagram::Rect& r) {
        for (int k = 4; k >= 1; k--) {
            const float pad = s(float(k) * 3.0f);
            dl->AddRectFilled(ImVec2(r.x0 - pad, r.y0 + s(7) - pad * 0.4f),
                              ImVec2(r.x1 + pad, r.y1 + s(11) + pad * 0.7f),
                              rgba(0, 0, 0, 0.11f), s(34) + pad);
        }
    };
    draw_shell_shadow(lay.lid);
    draw_shell_shadow(lay.lower);

    // Shoulder buttons peeking behind the lower half's upper edge.
    auto draw_shoulder = [&](float vx0, float vx1, bool left_side) {
        const ImVec2 lo = pt(vx0, 314.0f), hi = pt(vx1, 338.0f);
        rect_vgrad(dl, lo, hi, s(14.0f), rgba(74, 92, 134), rgba(22, 34, 62), ImDrawFlags_RoundCornersTop);
        dl->AddRect(lo, hi, rgba(0, 0, 0, 0.55f), s(14.0f), ImDrawFlags_RoundCornersTop, std::max(1.0f, s(1.2f)));
        const ImVec2 hl_a = pt(left_side ? vx0 + 12.0f : vx0 + 10.0f, 318.0f);
        const ImVec2 hl_b = pt(left_side ? vx1 - 10.0f : vx1 - 12.0f, 318.0f);
        dl->AddLine(hl_a, hl_b, rgba(255, 255, 255, 0.24f), std::max(1.0f, s(1.4f)));
    };
    draw_shoulder(270.0f, 378.0f, true);
    draw_shoulder(682.0f, 790.0f, false);

    // Upper lid: midnight navy gradient, upper specular gloss, and subtle cyan-blue rim.
    {
        const ImVec2 lo = to_lo(lay.lid), hi = to_hi(lay.lid);
        rect_vgrad(dl, lo, hi, s(34.0f), rgba(32, 52, 96), rgba(14, 27, 58));
        dl->PushClipRect(lo, ImVec2(hi.x, lo.y + s(96.0f)), true);
        rect_vgrad(dl, ImVec2(lo.x + s(1), lo.y + s(1)), ImVec2(hi.x - s(1), lo.y + s(96.0f)), s(33.0f),
                   rgba(255, 255, 255, 0.11f), rgba(255, 255, 255, 0.0f), ImDrawFlags_RoundCornersTop);
        dl->PopClipRect();
        const int rim_v0 = dl->VtxBuffer.Size;
        dl->AddRect(lo, hi, rgba(159, 211, 255, 0.52f), s(34.0f), 0, std::max(1.2f, s(1.6f)));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, rim_v0, dl->VtxBuffer.Size, lo, hi,
                                                      rgba(159, 211, 255, 0.55f), rgba(42, 107, 255, 0.45f));
    }

    // Speaker dot clusters flanking the top screen.
    auto draw_speaker = [&](float base_x) {
        const float dx3[3] = {0.0f, 12.0f, 24.0f};
        const float dx2[2] = {6.0f, 18.0f};
        for (float dx : dx3) {
            dl->AddCircleFilled(pt(base_x + dx, 146.0f), std::max(1.2f, s(2.7f)), rgba(6, 11, 24, 0.92f), 12);
            dl->AddCircleFilled(pt(base_x + dx, 168.0f), std::max(1.2f, s(2.7f)), rgba(6, 11, 24, 0.92f), 12);
        }
        for (float dx : dx2) {
            dl->AddCircleFilled(pt(base_x + dx, 157.0f), std::max(1.2f, s(2.7f)), rgba(6, 11, 24, 0.92f), 12);
        }
    };
    draw_speaker(ds_diagram::kConsoleDx + 88.0f);
    draw_speaker(ds_diagram::kConsoleDx + 488.0f);

    // Lower half: matching midnight navy shell + specular rim.
    {
        const ImVec2 lo = to_lo(lay.lower), hi = to_hi(lay.lower);
        rect_vgrad(dl, lo, hi, s(34.0f), rgba(26, 45, 86), rgba(11, 21, 46));
        dl->PushClipRect(lo, ImVec2(hi.x, lo.y + s(72.0f)), true);
        rect_vgrad(dl, ImVec2(lo.x + s(1), lo.y + s(1)), ImVec2(hi.x - s(1), lo.y + s(72.0f)), s(33.0f),
                   rgba(255, 255, 255, 0.08f), rgba(255, 255, 255, 0.0f), ImDrawFlags_RoundCornersTop);
        dl->PopClipRect();
        const int rim_v0 = dl->VtxBuffer.Size;
        dl->AddRect(lo, hi, rgba(159, 211, 255, 0.50f), s(34.0f), 0, std::max(1.2f, s(1.6f)));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, rim_v0, dl->VtxBuffer.Size, lo, hi,
                                                      rgba(159, 211, 255, 0.50f), rgba(42, 107, 255, 0.45f));
    }

    // Screen bezel + glowing screen background helper.
    auto draw_screen_panel = [&](const ds_diagram::Rect& bezel, const ds_diagram::Rect& scr, bool top_screen, bool gold) {
        const ImVec2 blo = to_lo(bezel), bhi = to_hi(bezel);
        dl->AddRectFilled(blo, bhi, rgba(7, 11, 22), s(12.0f));
        dl->AddRect(blo, bhi, rgba(0, 0, 0, 0.65f), s(12.0f), 0, std::max(1.0f, s(1.2f)));
        dl->AddRect(ImVec2(blo.x + 1, blo.y + 1), ImVec2(bhi.x - 1, bhi.y - 1), rgba(255, 255, 255, 0.08f), s(11.0f), 0, 1.0f);

        const ImVec2 slo = to_lo(scr), shi = to_hi(scr);
        const ImU32 scr_tl = gold ? rgba(46, 36, 14) : rgba(11, 34, 87);
        const ImU32 scr_br = gold ? rgba(20, 16, 8) : rgba(5, 16, 46);
        rect_dgrad(dl, slo, shi, s(2.0f), scr_tl, scr_br);

        dl->PushClipRect(slo, shi, true);
        // Subtle diagonal lines and soft central glow (matching ds.svg).
        const float sw = scr.width(), sh = scr.height();
        const float step = std::max(10.0f, s(16.0f));
        for (float x = slo.x - sh * 0.53f; x < shi.x; x += step) {
            dl->AddLine(ImVec2(x + sh * 0.53f, slo.y), ImVec2(x, shi.y), rgba(255, 255, 255, 0.035f), std::max(1.0f, s(1.5f)));
        }
        const ImVec2 sc_mid((slo.x + shi.x) * 0.5f, slo.y + sh * 0.44f);
        const ImU32 glow_col = gold ? kYellow : kCyan;
        for (int g = 3; g >= 1; g--) {
            dl->AddCircleFilled(sc_mid, sw * (0.18f * float(g)), faded(glow_col, 0.032f * float(4 - g)), 32);
        }
        if (top_screen) {
            const ImVec2 bar[4] = {slo, ImVec2(slo.x + sw * 0.60f, slo.y),
                                   ImVec2(slo.x + sw * 0.55f, slo.y + std::max(2.5f, s(5.0f))),
                                   ImVec2(slo.x, slo.y + std::max(2.5f, s(5.0f)))};
            dl->AddConvexPolyFilled(bar, 4, faded(kCyan, 0.65f));
        } else {
            const float bh = std::max(2.5f, s(5.0f));
            const ImVec2 bar[4] = {ImVec2(shi.x - sw * 0.45f, shi.y - bh), ImVec2(shi.x, shi.y - bh),
                                   shi, ImVec2(shi.x - sw * 0.50f, shi.y)};
            dl->AddConvexPolyFilled(bar, 4, faded(gold ? kYellow : kBlue, gold ? 0.85f : 0.65f));
        }
        dl->PopClipRect();
        dl->AddRect(slo, shi, gold ? faded(kYellow, 0.85f * pulse) : rgba(58, 208, 255, 0.22f), s(2.0f), 0,
                    gold ? std::max(1.5f, s(2.0f)) : 1.0f);
    };
    draw_screen_panel(lay.top_bezel, lay.top_screen, true, false);
    draw_screen_panel(lay.bottom_bezel, lay.bottom_screen, false, waiting_now);

    // Central hinge bar with metallic cylindrical shading, microphone pinhole, and green power LED.
    {
        const ImVec2 hlo = to_lo(lay.hinge), hhi = to_hi(lay.hinge);
        const float hmid_y = hlo.y + (hhi.y - hlo.y) * 0.45f;
        dl->AddRectFilled(hlo, hhi, rgba(16, 22, 40), s(16.0f));
        dl->PushClipRect(hlo, ImVec2(hhi.x, hmid_y), true);
        rect_vgrad(dl, hlo, ImVec2(hhi.x, hmid_y + s(2)), s(16.0f), rgba(11, 16, 32), rgba(74, 88, 126), ImDrawFlags_RoundCornersTop);
        dl->PopClipRect();
        dl->PushClipRect(ImVec2(hlo.x, hmid_y), hhi, true);
        rect_vgrad(dl, ImVec2(hlo.x, hmid_y - s(2)), hhi, s(16.0f), rgba(74, 88, 126), rgba(10, 15, 28), ImDrawFlags_RoundCornersBottom);
        dl->PopClipRect();
        // Hinge barrel seams.
        for (float sx_v : {398.0f, 662.0f}) {
            const float sx = pt(sx_v, 300.0f).x;
            dl->AddLine(ImVec2(sx, hlo.y + s(2)), ImVec2(sx, hhi.y - s(2)), rgba(0, 0, 0, 0.45f), std::max(1.0f, s(1.3f)));
            dl->AddLine(ImVec2(sx + std::max(1.0f, s(1.4f)), hlo.y + s(3)),
                        ImVec2(sx + std::max(1.0f, s(1.4f)), hhi.y - s(3)), rgba(255, 255, 255, 0.08f), 1.0f);
        }
        dl->AddRect(hlo, hhi, rgba(0, 0, 0, 0.55f), s(16.0f), 0, std::max(1.0f, s(1.2f)));

        // Microphone pinhole (centre).
        dl->AddCircleFilled(pt(ds_diagram::kConsoleDx + 300.0f, 320.0f), std::max(1.4f, s(2.4f)), rgba(5, 8, 15), 12);

        // Glowing green power LED on the right side of the hinge.
        const ImVec2 led = pt(ds_diagram::kConsoleDx + 420.0f, 320.0f);
        dl->AddCircleFilled(led, std::max(4.0f, s(10.0f)), rgba(56, 232, 130, 0.11f), 20);
        dl->AddCircleFilled(led, std::max(2.6f, s(5.8f)), rgba(56, 232, 130, 0.28f), 16);
        dl->AddCircleFilled(led, std::max(1.8f, s(3.1f)), rgba(68, 240, 140), 16);
        dl->AddCircleFilled(led, std::max(0.8f, s(1.2f)), rgba(220, 255, 234, 0.9f), 12);

        // Subtle secondary amber indicator next to it.
        dl->AddCircleFilled(pt(ds_diagram::kConsoleDx + 436.0f, 320.0f), std::max(1.6f, s(2.6f)), rgba(255, 130, 34, 0.45f), 12);
    }

    // D-pad (left of bottom screen).
    {
        const ImVec2 dc = pt(326.0f, 430.0f);
        circle_vgrad(dl, dc, s(54.0f), rgba(8, 13, 26, 0.65f), rgba(30, 40, 70, 0.48f), 40);
        auto cross_path = [&](float dy) {
            dl->PathClear();
            const float L = s(40.0f), H = s(14.0f), R = s(4.5f);
            auto p = [&](float x, float y) { return ImVec2(dc.x + x, dc.y + y + dy); };
            auto arc = [&](float x, float y, float a0) { dl->PathArcTo(p(x, y), R, a0, a0 + IM_PI * 0.5f, 5); };
            arc(-H + R, -L + R, IM_PI);
            arc(H - R, -L + R, IM_PI * 1.5f);
            dl->PathLineTo(p(H, -H));
            arc(L - R, -H + R, IM_PI * 1.5f);
            arc(L - R, H - R, 0.0f);
            dl->PathLineTo(p(H, H));
            arc(H - R, L - R, 0.0f);
            arc(-H + R, L - R, IM_PI * 0.5f);
            dl->PathLineTo(p(-H, H));
            arc(-L + R, H - R, IM_PI * 0.5f);
            arc(-L + R, -H + R, IM_PI);
            dl->PathLineTo(p(-H, -H));
        };
        cross_path(s(2.4f));
        dl->PathFillConcave(rgba(7, 11, 22, 0.85f));
        cross_path(0.0f);
        const int v0 = dl->VtxBuffer.Size;
        dl->PathFillConcave(rgba(58, 72, 108));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, ImVec2(dc.x, dc.y - s(40)),
                                                      ImVec2(dc.x, dc.y + s(40)), rgba(58, 72, 108), rgba(21, 28, 48));
        cross_path(0.0f);
        dl->PathStroke(rgba(255, 255, 255, 0.14f), ImDrawFlags_Closed, std::max(1.0f, s(1.1f)));
        dl->AddCircleFilled(dc, s(7.0f), rgba(0, 0, 0, 0.28f), 20);

        // Directional triangles on each arm (indices 1=UP, 2=LEFT, 3=DOWN, 4=RIGHT in kSpots).
        auto arm_col = [&](int idx) {
            if (ctrl_wait[size_t(idx)]) return kYellow;
            if (ctrl_hover[size_t(idx)] || same(g_panel.ds_chosen, lay.controls[size_t(idx)].key)) return kCyan;
            return rgba(143, 163, 203, 0.65f);
        };
        dl->AddTriangleFilled(pt(326, 396), pt(331, 403), pt(321, 403), arm_col(1));  // UP
        dl->AddTriangleFilled(pt(292, 430), pt(299, 425), pt(299, 435), arm_col(2));  // LEFT
        dl->AddTriangleFilled(pt(326, 464), pt(331, 457), pt(321, 457), arm_col(3));  // DOWN
        dl->AddTriangleFilled(pt(360, 430), pt(353, 425), pt(353, 435), arm_col(4));  // RIGHT
    }

    // Face buttons X, A, B, Y (indices 6, 7, 8, 9 in kSpots).
    {
        const ImVec2 fc = pt(734.0f, 430.0f);
        circle_vgrad(dl, fc, s(58.0f), rgba(8, 13, 26, 0.55f), rgba(30, 40, 70, 0.42f), 40);
        const struct {
            int idx;
            const char* ch;
        } faces[4] = {{6, "X"}, {7, "A"}, {8, "B"}, {9, "Y"}};
        const float letter_px = std::max(8.5f, s(15.0f));
        for (const auto& f : faces) {
            const ds_diagram::ControlLayout& c = lay.controls[size_t(f.idx)];
            const ImVec2 center(c.hotspot.cx(), c.hotspot.cy());
            const float r = s(16.0f);
            dl->AddCircleFilled(ImVec2(center.x, center.y + s(2.0f)), r, rgba(8, 12, 24), 28);
            circle_vgrad(dl, center, r, rgba(60, 74, 110), rgba(21, 28, 48), 28);
            dl->AddCircle(center, r, rgba(255, 255, 255, 0.16f), 28, std::max(1.0f, s(1.1f)));
            const ImU32 ink = ctrl_wait[size_t(f.idx)]
                                  ? kYellow
                                  : (ctrl_hover[size_t(f.idx)] || same(g_panel.ds_chosen, c.key)) ? IM_COL32_WHITE
                                                                                                 : rgba(154, 174, 212);
            centered_glyph_text(dl, g_fonts.bold, letter_px, center, ink, f.ch);
        }
    }

    // START & SELECT pills (indices 10, 11 in kSpots) + crisp hardware labels.
    {
        const float micro_px = std::max(7.5f, s(9.5f));
        const struct {
            int idx;
            float y;
            const char* label;
        } sys[2] = {{10, 520.0f, "START"}, {11, 552.0f, "SELECT"}};
        for (const auto& b : sys) {
            const ImVec2 plo = pt(736.0f, b.y - 6.0f), phi = pt(762.0f, b.y + 6.0f);
            dl->AddRectFilled(ImVec2(plo.x, plo.y + s(1.6f)), ImVec2(phi.x, phi.y + s(1.6f)), rgba(8, 12, 24), s(6.0f));
            rect_vgrad(dl, plo, phi, s(6.0f), rgba(60, 74, 110), rgba(21, 28, 48));
            dl->AddRect(plo, phi, rgba(255, 255, 255, 0.16f), s(6.0f), 0, std::max(1.0f, s(1.1f)));
            const ImVec2 ts = g_fonts.bold->CalcTextSizeA(micro_px, FLT_MAX, 0.0f, b.label);
            const ImVec2 anchor = pt(728.0f, b.y);
            const ImU32 ink = ctrl_wait[size_t(b.idx)]
                                  ? kYellow
                                  : (ctrl_hover[size_t(b.idx)] || same(g_panel.ds_chosen, lay.controls[size_t(b.idx)].key))
                                        ? pale
                                        : rgba(124, 144, 184, 0.85f);
            dl->AddText(g_fonts.bold, micro_px, ImVec2(std::floor(anchor.x - ts.x), std::floor(anchor.y - ts.y * 0.5f)), ink, b.label);
        }
    }

    // Bottom-left subtle accent LED and bottom-right stylus slot.
    dl->AddCircleFilled(pt(326.0f, 558.0f), std::max(1.6f, s(2.8f)), faded(kCyan, 0.58f), 14);
    dl->AddRectFilled(pt(752.0f, 606.0f), pt(778.0f, 611.0f), rgba(5, 8, 15, 0.72f), s(2.5f));

    // --- 3. Leader lines (idle pass first, highlighted pass on top) ---
    auto is_lit = [&](int i) {
        return ctrl_wait[size_t(i)] || ctrl_hover[size_t(i)] || same(g_panel.ds_chosen, lay.controls[size_t(i)].key);
    };
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < ds_diagram::kButtonCount; i++) {
            const bool lit = is_lit(i);
            if ((pass == 0) == lit) continue;
            const ds_diagram::ControlLayout& c = lay.controls[size_t(i)];
            ImVec2 pts[4];
            for (int k = 0; k < c.line_count; k++) pts[k] = ImVec2(c.line[size_t(k)].x, c.line[size_t(k)].y);
            if (!lit) {
                dl->AddPolyline(pts, c.line_count, rgba(120, 190, 255, 0.30f), ImDrawFlags_None, std::max(1.1f, s(1.3f)));
            } else {
                const bool wait = ctrl_wait[size_t(i)];
                const ImU32 col = wait ? kYellow : kCyan;
                const float alpha = wait ? pulse : (ctrl_hover[size_t(i)] ? 1.0f : 0.88f);
                dl->AddPolyline(pts, c.line_count, faded(col, 0.24f * alpha), ImDrawFlags_None, std::max(3.6f, s(4.8f)));
                dl->AddPolyline(pts, c.line_count, faded(col, alpha), ImDrawFlags_None, std::max(1.6f, s(2.0f)));
                dl->AddCircleFilled(pts[0], std::max(2.0f, s(2.6f)), faded(col, alpha), 12);
                dl->AddCircleFilled(pts[c.line_count - 1], std::max(2.0f, s(2.6f)), faded(col, alpha), 12);
            }
        }
    }

    // --- 4. Console button hotspot highlights ---
    for (int i = 0; i < ds_diagram::kButtonCount; i++) {
        if (!is_lit(i)) continue;
        const ds_diagram::ControlLayout& c = lay.controls[size_t(i)];
        const bool wait = ctrl_wait[size_t(i)];
        const bool hov = ctrl_hover[size_t(i)];
        const ImU32 col = wait ? kYellow : kCyan;
        const float strength = wait ? pulse : (hov ? 1.0f : 0.85f);
        const ImVec2 hlo = to_lo(c.hotspot), hhi = to_hi(c.hotspot);
        if (c.circular) {
            const ImVec2 center(c.hotspot.cx(), c.hotspot.cy());
            const float r = c.hotspot.width() * 0.5f;
            dl->AddCircleFilled(center, r + s(4.5f), faded(col, 0.14f * strength), 32);
            dl->AddCircleFilled(center, r, faded(col, (hov || wait ? 0.24f : 0.16f) * strength), 32);
            dl->AddCircle(center, r, faded(col, strength), 32, std::max(1.6f, s(2.1f)));
        } else {
            const float r = c.hotspot_radius;
            dl->AddRectFilled(ImVec2(hlo.x - s(3.5f), hlo.y - s(3.5f)), ImVec2(hhi.x + s(3.5f), hhi.y + s(3.5f)),
                              faded(col, 0.14f * strength), r + s(3.0f));
            dl->AddRectFilled(hlo, hhi, faded(col, (hov || wait ? 0.24f : 0.16f) * strength), r);
            dl->AddRect(hlo, hhi, faded(col, strength), r, 0, std::max(1.6f, s(2.1f)));
        }
    }

    // --- 5. Clickable slanted callout badges (left & right columns) ---
    for (int i = 0; i < ds_diagram::kButtonCount; i++) {
        const ds_diagram::ControlLayout& c = lay.controls[size_t(i)];
        const bool wait = ctrl_wait[size_t(i)];
        const bool hov = ctrl_hover[size_t(i)];
        const bool chosen = same(g_panel.ds_chosen, c.key);
        const ImVec2 blo = to_lo(c.badge), bhi = to_hi(c.badge);
        const float bh = c.badge.height(), cy = c.badge.cy();

        if (wait) {
            glow(dl, blo, bhi, lean, rgba(255, 211, 77, 0.34f * pulse), U(10), 0, U(3), true);
        } else if (hov || chosen) {
            glow(dl, blo, bhi, lean, rgba(58, 208, 255, hov ? 0.30f : 0.20f), U(9), 0, U(3), true);
        }
        const ImU32 top_bg = wait   ? rgba(74, 58, 12, 0.95f)
                             : hov  ? rgba(32, 60, 120, 0.96f)
                             : chosen ? rgba(26, 48, 98, 0.94f)
                                    : rgba(18, 34, 74, 0.90f);
        const ImU32 bot_bg = wait   ? rgba(32, 24, 6, 0.95f)
                             : hov  ? rgba(14, 28, 60, 0.96f)
                             : chosen ? rgba(10, 18, 44, 0.94f)
                                    : rgba(8, 16, 40, 0.90f);
        slanted_path(dl, blo, bhi, lean, cy, U(3), ImDrawFlags_RoundCornersAll);
        const int bv0 = dl->VtxBuffer.Size;
        dl->PathFillConvex(top_bg);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, bv0, dl->VtxBuffer.Size, ImVec2(blo.x, blo.y), ImVec2(blo.x, bhi.y),
                                                      top_bg, bot_bg);

        const ImU32 edge = wait ? kYellow : (hov || chosen) ? kCyan : rgba(120, 190, 255, 0.32f);
        outline(dl, blo, bhi, lean, edge, (wait || hov || chosen) ? U(1.4f) : U(1.0f), cy, U(3));
        if (ctrl_nav_focus[size_t(i)]) draw_focus_ring(dl, blo, bhi, lean);

        // Badge interior: DS button name (yellow) + primary bound keycap / controller glyph.
        const Action* act = find_action(c.key);
        const char* label = act ? act->name() : c.key;
        const std::vector<std::string> items = list_items(get(binding_section(gamepad), c.key));
        const bool has_input = !items.empty();
        InputView view = has_input ? input_view(items[0], gamepad, family) : InputView{};

        const float pad_x = bh * 0.36f * lean + std::max(6.0f, s(11.0f));
        const float in_x0 = blo.x + pad_x, in_x1 = bhi.x - pad_x;
        const float in_w = std::max(24.0f, in_x1 - in_x0);
        const float gap = std::max(5.0f, s(9.0f));

        const float saved_u = g_u;
        float view_u = std::min(saved_u, bh / 27.5f);
        float name_px = std::clamp(s(23.0f), 14.0f, bh * 0.74f);

        auto measure_input = [&](float vu) {
            g_u = vu;
            if (wait) return text_size(strong, 12.0f, "…").x;
            if (!has_input) return text_size(g_fonts.label, 12.0f, "—").x;
            return view_width(view);
        };
        float input_w = measure_input(view_u);
        ImVec2 name_sz = strong->CalcTextSizeA(name_px, FLT_MAX, 0.0f, label);
        // A long key name ("Umschalt links") would cover the button's: "LShift" says it in less.
        if (has_input && !wait && !gamepad && name_sz.x * 0.72f + gap + input_w > in_w) {
            for (const auto& [side, letter] : {std::pair{"Left ", "L"}, std::pair{"Right ", "R"}}) {
                const std::string_view key = items[0];
                if (!key.starts_with(side)) continue;
                view.text = letter + std::string(key.substr(std::strlen(side)));
                input_w = measure_input(view_u);
            }
        }
        if (name_sz.x + gap + input_w > in_w) {
            const float shrink = std::max(0.72f, (in_w - gap - input_w) / std::max(1.0f, name_sz.x));
            name_px *= shrink;
            name_sz = strong->CalcTextSizeA(name_px, FLT_MAX, 0.0f, label);
        }
        if (name_sz.x + gap + input_w > in_w && has_input && !wait) {
            const float fit_u = std::max(0.72f, (in_w - gap - name_sz.x) / std::max(1.0f, input_w));
            view_u *= fit_u;
            input_w = measure_input(view_u);
        }

        const float clip_inset = bh * 0.22f * lean;
        dl->PushClipRect(ImVec2(blo.x + clip_inset, blo.y), ImVec2(bhi.x - clip_inset, bhi.y), true);
        const ImU32 name_col = wait ? rgba(255, 238, 150) : kYellow;
        const float name_x = c.side == ds_diagram::Side::Left ? (in_x1 - name_sz.x) : in_x0;
        const float input_x = c.side == ds_diagram::Side::Left ? in_x0 : (in_x1 - input_w);
        dl->AddText(strong, name_px, ImVec2(std::floor(name_x + 0.5f), std::floor(cy - name_sz.y * 0.5f + 0.5f)), name_col,
                    label);
        g_u = view_u;
        if (wait) {
            const ImVec2 es = text_size(strong, 12.0f, "…");
            text_at(dl, strong, 12.0f, ImVec2(input_x, cy - es.y * 0.5f), kYellow, "…");
        } else if (!has_input) {
            const ImVec2 ns = text_size(g_fonts.label, 12.0f, "—");
            text_at(dl, g_fonts.label, 12.0f, ImVec2(input_x, cy - ns.y * 0.5f), soft, "—");
        } else {
            draw_view(dl, input_x, cy, view, family, g_look ? pale : kSkInk);
        }
        g_u = saved_u;
        dl->PopClipRect();
    }

    // --- 6. Top DS screen: active device + layout note ---
    {
        const ImVec2 slo = to_lo(lay.top_screen), shi = to_hi(lay.top_screen);
        const float sw = lay.top_screen.width(), sh = lay.top_screen.height();
        const float cx = (slo.x + shi.x) * 0.5f;
        const float wrap_w = std::max(U(40), sw - s(16.0f));
        const char* dev_title = gamepad ? L("Controller") : L("Keyboard");
        const char* dev_note = gamepad
                                   ? L("Buttons by their place: A is the right one, whatever the controller.")
                                   : keys_by_position()
                                         ? L("Keys by their place: the names are those of your keyboard.")
                                         : L("Keys by the letter printed on your keyboard.");
        float title_px = std::max(17.5f, s(29.0f));
        ImVec2 tsz = strong->CalcTextSizeA(title_px, FLT_MAX, 0.0f, dev_title);
        if (tsz.x > wrap_w) {
            title_px *= wrap_w / tsz.x;
            tsz = strong->CalcTextSizeA(title_px, FLT_MAX, 0.0f, dev_title);
        }
        const float note_px = std::max(10.0f, s(13.0f));
        const float note_h = draw_centered_wrapped(dl, g_fonts.text, note_px, cx, 0.0f, wrap_w, pale, dev_note, true);
        const float gap_y = s(6.0f);
        const float y0 = slo.y + (sh - (tsz.y + gap_y + note_h)) * 0.5f;

        dl->PushClipRect(slo, shi, true);
        const ImVec2 tpos(std::floor(cx - tsz.x * 0.5f + 0.5f), std::floor(y0 + 0.5f));
        dl->AddText(strong, title_px, ImVec2(tpos.x, tpos.y + std::max(1.0f, s(1.5f))), faded(kCyan, 0.35f), dev_title);
        dl->AddText(strong, title_px, tpos, IM_COL32_WHITE, dev_title);
        draw_centered_wrapped(dl, g_fonts.text, note_px, cx, y0 + tsz.y + gap_y, wrap_w, rgba(214, 232, 255, 0.86f), dev_note);
        dl->PopClipRect();
    }

    // --- 7. Bottom DS screen: waiting prompt + Cancel button, swap notice, or hovered/selected hint ---
    {
        const ImVec2 slo = to_lo(lay.bottom_screen), shi = to_hi(lay.bottom_screen);
        const float sw = lay.bottom_screen.width(), sh = lay.bottom_screen.height();
        const float cx = (slo.x + shi.x) * 0.5f;
        const float wrap_w = std::max(U(40), sw - s(16.0f));
        const float note_px = std::max(10.0f, s(13.0f));

        dl->PushClipRect(slo, shi, true);
        if (waiting_now) {
            const Action* active_act = find_action(g_pending.key.c_str());
            const char* active_name = active_act ? active_act->name() : g_pending.key.c_str();
            const char* prompt = gamepad ? L("Press a button or move a stick") : L("Press a key…");
            const char* cancel = L("Cancel");

            float title_px = std::max(17.5f, s(29.0f));
            ImVec2 tsz = strong->CalcTextSizeA(title_px, FLT_MAX, 0.0f, active_name);
            if (tsz.x > wrap_w) {
                title_px *= wrap_w / tsz.x;
                tsz = strong->CalcTextSizeA(title_px, FLT_MAX, 0.0f, active_name);
            }
            const float prompt_h = draw_centered_wrapped(dl, g_fonts.text, note_px, cx, 0.0f, wrap_w, IM_COL32_WHITE, prompt, true);
            const float btn_w = std::min(sk_width(cancel, nullptr, SkSize::Sm), wrap_w);
            const float btn_h = U(metrics(SkSize::Sm).height);
            const float g1 = s(5.0f), g2 = s(8.0f);
            const float total_h = tsz.y + g1 + prompt_h + g2 + btn_h;
            const float y0 = slo.y + std::max(s(8.0f), (sh - total_h) * 0.5f);

            const ImVec2 tpos(std::floor(cx - tsz.x * 0.5f + 0.5f), std::floor(y0 + 0.5f));
            dl->AddText(strong, title_px, ImVec2(tpos.x, tpos.y + std::max(1.0f, s(1.5f))), faded(kYellow, 0.35f),
                        active_name);
            dl->AddText(strong, title_px, tpos, kYellow, active_name);
            draw_centered_wrapped(dl, g_fonts.text, note_px, cx, y0 + tsz.y + g1, wrap_w, faded(IM_COL32_WHITE, pulse), prompt);
            ImGui::SetCursorScreenPos(ImVec2(std::floor(cx - btn_w * 0.5f), std::floor(y0 + tsz.y + g1 + prompt_h + g2)));
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            if (sk(cancel, nullptr, Tone::Glass, SkSize::Sm, btn_w, false, "##ds_cancel")) g_pending.active = false;
            ImGui::PopItemFlag();
        } else if (!g_pending.notice.empty() && hovered_idx < 0) {
            const float nh = draw_centered_wrapped(dl, g_fonts.text, note_px, cx, 0.0f, wrap_w, kYellow, g_pending.notice.c_str(), true);
            draw_centered_wrapped(dl, g_fonts.text, note_px, cx, slo.y + (sh - nh) * 0.5f, wrap_w, kYellow, g_pending.notice.c_str());
        } else {
            const char* focus_key = hovered_idx >= 0 ? lay.controls[size_t(hovered_idx)].key : g_panel.ds_chosen.c_str();
            const Action* focus_act = find_action(focus_key);
            const char* focus_name = focus_act ? focus_act->name() : focus_key;
            const char* hint = L("Choose a button on the DS, then press the key or button to bind.");

            float title_px = std::max(17.0f, s(27.0f));
            ImVec2 tsz = strong->CalcTextSizeA(title_px, FLT_MAX, 0.0f, focus_name);
            if (tsz.x > wrap_w) {
                title_px *= wrap_w / tsz.x;
                tsz = strong->CalcTextSizeA(title_px, FLT_MAX, 0.0f, focus_name);
            }
            const float hint_h = draw_centered_wrapped(dl, g_fonts.text, note_px, cx, 0.0f, wrap_w, pale, hint, true);
            const float gap_y = s(6.0f);
            const float y0 = slo.y + (sh - (tsz.y + gap_y + hint_h)) * 0.5f;
            const ImU32 title_col = hovered_idx >= 0 ? kCyan : pale;
            dl->AddText(strong, title_px, ImVec2(std::floor(cx - tsz.x * 0.5f + 0.5f), std::floor(y0 + 0.5f)), title_col,
                        focus_name);
            draw_centered_wrapped(dl, g_fonts.text, note_px, cx, y0 + tsz.y + gap_y, wrap_w, rgba(214, 232, 255, 0.82f), hint);
        }
        dl->PopClipRect();
    }
    ImGui::PopID();

    // Subtle divider separating the interactive DS diagram from the full bindings rows below.
    const float end_y = lay.stage.y1 + U(10);
    dl->AddLine(ImVec2(origin.x, end_y - U(2)), ImVec2(origin.x + avail_w, end_y - U(2)), kLine, 1.0f);
    ImGui::SetCursorScreenPos(ImVec2(origin.x, end_y));
    ImGui::Dummy(ImVec2(avail_w, 0));
}

// The port's shortcuts that do nothing online (fair play): not listed in the online menu.
bool online_hidden_shortcut(const char* key) {
    static const char* const kHidden[] = {"fast_forward", "fast_forward_toggle", "turbo",          "turbo_toggle",
                                          "rewind",       "save_state",          "load_state",     "state_slot_prev",
                                          "state_slot_next", "pause", "photo_mode", "goal_replay"};
    for (const char* k : kHidden) {
        if (std::strcmp(k, key) == 0) return true;
    }
    return false;
}

void bindings_rows(const Action* actions, size_t count, bool gamepad, Family family) {
    for (size_t i = 0; i < count; i++) {
        if (g_session.options.online && online_hidden_shortcut(actions[i].key)) continue;
        if (!g_session.options.photo_available && photo_shortcut(actions[i].key)) continue;
        const float w = binding_chips(actions[i], gamepad, family, false);
        const char* help = shortcut_help(actions[i].key);
        char together[200];
        if (gamepad && std::strcmp(actions[i].key, "menu") == 0) {  // Steam keeps the Xbox / PS / Home button (pad_holds.h)
            std::snprintf(together, sizeof together, L("%s and %s pressed together open this menu too."),
                          input_view("back", true, family).text.c_str(), input_view("start", true, family).text.c_str());
            help = together;
        }
        opt(actions[i].name(), help, w, U(30), [&] { binding_chips(actions[i], gamepad, family, true); });
    }
}

// A change is felt at once, at the strength chosen.
void rumble_row() {
    const std::string before = get("gamepad", "rumble");
    choice_row(L("Vibrations (trial)"), L("Short vibrations of the controller in the matches: shots, techniques, saves, duels and goals."), "gamepad",
               "rumble", {"off", "light", "medium", "strong"}, {L("Off"), L("Light"), L("Medium"), L("Strong")});
    const std::string now = get("gamepad", "rumble");
    if (now == before) return;
    RumbleMotors::Order order;
    if (RumbleMotors().play(MatchRumble::kShot, rumble_strength(now), 0, order))
        if (SDL_Gamepad* pad = SDL_GetGamepadFromID(held_gamepad())) SDL_RumbleGamepad(pad, order.low, order.high, order.ms);
}

void controls_page() {
    std::string pad_name;
    const SDL_GamepadType type = connected_pad(&pad_name);
    if (!g_panel.view_chosen) g_panel.gamepad_view = gamepad_used_last() && !same(get("ui", "button_icons"), "keyboard");
    const Family family = family_of(type);
    if (hold_b_known()) {
        section(L("MOVEMENT"), true);
        hold_b_row();
    }
    section(L("KEYS"), !hold_b_known());
    const std::string device_desc = pad_name.empty() ? L("No controller connected")
                                                     : std::string(L("Controller detected: ")) + pad_name;
    const int device = list_row(L("Device to set up"), device_desc.c_str(), "device", {L("Keyboard"), L("Controller")}, g_panel.gamepad_view ? 1 : 0);
    if (device >= 0) {
        g_panel.gamepad_view = device == 1;
        g_panel.view_chosen = true;
        g_pending.active = false;
    }
    if (g_session.options.trials) toggle_row(L("Play with the buttons"),
               L("On: the buttons do what the stylus does, matches included (move, pass, shoot). Off: as on the DS, a match is played with the stylus or the mouse."),
               "game", "button_play");
    if (g_session.options.trials && get_bool("game", "button_play"))
        choice_row(L("Match with the buttons"),
                   L("New: our player is picked and stops by himself, a white arrow shows who gets the pass, and L stops the match to draw the runs. Before: the older way."),
                   "game", "button_style", {"second", "first"}, {L("New (trial)"), L("Before")});
    if (g_session.options.trials && g_panel.gamepad_view) rumble_row();
    section(L("DS BUTTONS"));
    ds_controls_diagram(g_panel.gamepad_view, family);
    bindings_rows(kDsButtons, std::size(kDsButtons), g_panel.gamepad_view, family);
    section(L("TOUCH SCREEN"));
    if (g_panel.gamepad_view) {
        choice_row(L("Stylus cursor"),
                   L("The stick that moves a cursor over the bottom screen, to play without a mouse."),
                   "gamepad", "cursor_stick", {"right", "left", "off"}, {L("Right stick"), L("Left stick"), L("Off")});
        const bool off = same(get("gamepad", "cursor_stick"), "off");
        opt(L("Cursor speed"), L("How fast the cursor crosses the screen."), U(kSliderW), U(20), [&] {
            ImGui::BeginDisabled(off);
            int speed = g_session.config->get_int("gamepad", "cursor_speed", 1, 10);
            if (slider("##cursor_speed", speed, 1, 10, 1, "")) store("gamepad", "cursor_speed", std::to_string(speed));
            ImGui::EndDisabled();
        }, off);
        toggle_row(L("Cursor acceleration"),
                   L("Slower near the middle of the stick for aiming, faster when it stays pushed all the way."),
                   "gamepad", "cursor_acceleration", off);
    }
    bindings_rows(kStylusActions, std::size(kStylusActions), g_panel.gamepad_view, family);
    note(g_panel.gamepad_view
             ? L("Touch: the stylus stays down at the cursor while held; moving the cursor meanwhile draws a line (passes, runs, shots in a match). Tap: a short touch at the cursor.")
             : L("Touch and Tap act at the controller's cursor; the mouse's left button is the stylus too."));
    section(L("SHORTCUTS"));
    bindings_rows(kPlayShortcuts, std::size(kPlayShortcuts), g_panel.gamepad_view, family);
    if (!g_session.options.online) {
        section(L("QUICK SAVES"));
        bindings_rows(kSaveShortcuts, std::size(kSaveShortcuts), g_panel.gamepad_view, family);
    }
    section(L("SCREEN AND PICTURES"));
    bindings_rows(kScreenShortcuts, std::size(kScreenShortcuts), g_panel.gamepad_view, family);
    if (g_session.options.online) {
        section(L("ONLINE"));
        bindings_rows(kOnlineShortcuts, std::size(kOnlineShortcuts), g_panel.gamepad_view, family);
    }
    note(L("Click an input to change it, + to add one. Right click, Delete or the controller's X removes the chosen one."));
    section(L("OPTIONS"));
    choice_row(L("Button icons"), L("The buttons shown in the menus: the same choice as in the launcher's Settings."), "ui",
               "button_icons", {kIconChoices[0], kIconChoices[1], kIconChoices[2], kIconChoices[3], kIconChoices[4]},
               {L("Auto"), "Xbox", "PlayStation", "Nintendo", L("Keyboard")});
    if (!g_panel.gamepad_view) {
        opt(L("Keep the place of the keys"),
            L("On: a key keeps its place whatever the keyboard layout (W A S D are Z Q S D on AZERTY). Off: the letter printed on it."),
            U(kToggleW), U(kToggleH), [] {
                bool on = keys_by_position();
                if (toggle("by_position", on)) set_keys_by_position(on);
            });
    }
}

// --- Game ------------------------------------------------------------------------------------

void match_difficulty_row() {
    if (!g_session.options.match_difficulty) return;
    choice_row(L("Match difficulty"),
               g_session.options.match_duels ? L("Normal is the original game. Hard and Expert: the rival team presses, marks, chooses its duels better, and its players are stronger.")
                                             : L("Normal is the original game. Hard and Expert: the rival team presses, marks and makes runs, and its players are stronger."),
               "game", "match_difficulty", {"normal", "hard", "expert"}, {L("Normal"), L("Hard"), L("Expert")});
}

void text_speed_row() {
    choice_row(L("Text speed"), L("How fast the letters of a dialogue appear. Instant shows each page at once."),
               "game", "text_speed", {"game", "fast", "instant"}, {L("As in the game"), L("Fast"), L("Instant")});
}

// Fast forward and rewind: shown in Solo only.
void speed_rows() {
    choice_row(L("Fast-forward speed"),
               L("How many times faster the game runs while fast-forward is held or switched on."),
               "game", "fast_forward_speed", {"2", "3", "4", "6", "8", "10"},
               {times(2), times(3), times(4), times(6), times(8), times(10)});
    // One list over [game] rewind and rewind_seconds.
    const char* const seconds[] = {"10", "30", "60", "120"};
    std::vector<std::string> lengths = {L("Off")};
    int length = get_bool("game", "rewind") ? -1 : 0;
    for (int i = 0; i < 4; i++) {
        lengths.push_back(std::string(seconds[i]) + " s");
        if (length < 0 && get("game", "rewind_seconds") == seconds[i]) length = i + 1;
    }
    const std::string own = get("game", "rewind_seconds") + " s";  // another length, from the file
    const int back = list_row(L("Rewind"), L("Hold the rewind key to go back in time, by as much as this; uses a little processor and memory."),
                              "rewind", lengths, length, false, own.c_str());
    if (back > 0) store("game", "rewind_seconds", seconds[back - 1]);
    if (back >= 0) store("game", "rewind", back ? "true" : "false");
}

// [accessibility] (roadmap 2.5): colour-vision filters, menu size and contrast, flashes, and
// presses instead of held keys.
void accessibility_page() {
    section(L("MENUS"), true);
    choice_row(L("Menu size"), L("Size of this menu and of the notices; larger than normal, the menu takes the whole window."),
               "accessibility", "ui_scale", {"75", "100", "125", "150", "175", "200"},
               {"75 %", "100 %", "125 %", "150 %", "175 %", "200 %"});
    toggle_row(L("High contrast"), L("This menu on a plain black frame, with brighter text and a thicker outline. On phones, touch controls use white symbols and stronger outlines."),
               "accessibility", "high_contrast");
    if (g_session.options.trials && !g_session.options.online)
        toggle_row(L("Distinct match markers"),
                   L("A white chevron marks the controlled player; a hollow diamond marks the pass target. Only for the existing button-play indicators."),
                   "accessibility", "match_markers");
    section(L("COLOURS AND FLASHES"));
    choice_row(L("Colour filter"),
               L("Recolours the picture so that the colours this colour vision mixes up are easier to tell apart."),
               "accessibility", "color_filter", {"off", "protanopia", "deuteranopia", "tritanopia"},
               {L("Off"), L("Protanopia"), L("Deuteranopia"), L("Tritanopia")});
    if (!same(get("accessibility", "color_filter"), "off")) {
        choice_row(L("Filter strength"), L("How much the colours are moved."), "accessibility", "color_strength",
                   {"25", "50", "75", "100"}, {"25 %", "50 %", "75 %", "100 %"});
    }
    toggle_row(L("Reduce flashes"),
               L("Softens the white flashes of the whole screen (super techniques): the brightness rises a little at a time."),
               "accessibility", "reduce_flashes");
    if (!g_session.options.online) {
        section(L("KEYS"));
        toggle_row(L("Press instead of hold"),
                   L("The fast-forward and Auto-A keys switch on and off with a press: no key to keep held."),
                   "accessibility", "hold_toggles");
    }
}

// The speedrun timer: Solo only, off by default.
void general_speedrun() {
    section(L("SPEEDRUN"));
    toggle_row(L("Speedrun timer"),
               L("In-game time in a corner of the screen, with splits at each chapter and each match won, and your personal best."),
               "ui", "speedrun_timer");
    if (get_bool("ui", "speedrun_timer")) {
        choice_row(L("Timer corner"), L("Where the timer sits on the screen."), "ui", "speedrun_corner",
                   {"top_left", "top_right", "bottom_left", "bottom_right"},
                   {L("Top left"), L("Top right"), L("Bottom left"), L("Bottom right")});
        note(L("Hold L + R + Select for one second to start a new run. Rewind, fast forward, quick saves and cheats mark the run as assisted."));
    }
}

// The languages of our menus: beside the page's title when it leaves them room, and on the Game page.
void choose_language(const std::function<int(const std::vector<std::string>&, int)>& list) {
    const std::vector<Language> tongues = languages();
    std::vector<std::string> names;
    int tongue = -1;  // the one in use, even when the file has another way to say it ("pt") or one this menu does not have
    for (size_t i = 0; i < tongues.size(); i++) {
        names.push_back(language_name(tongues[i]));
        if (tongues[i] == language()) tongue = int(i);
    }
    const int picked = list(names, tongue);
    if (picked >= 0 && picked != tongue) store("ui", "language", language_code(tongues[size_t(picked)]));
}

// Outdoors and in the matches: the hour and the weather drawn over the game's.
void atmosphere_rows() {
    section(L("ATMOSPHERE"));
    std::vector<const char*> hours = {"game", "cycle", "evening", "night", "clock"};
    std::vector<std::string> hour_names = {L("Default"), L("Dynamic"), L("Sunset"), L("Night"), L("Your PC's clock")};
    std::vector<const char*> weathers = {"game", "changing", "petals", "snow", "rain", "storm", "fog"};
    std::vector<std::string> weather_names = {L("Default"), L("Dynamic"), L("Cherry blossom"), L("Snow"), L("Rain"), L("Storm"), L("Fog")};
    if (g_session.options.trials) {
        hours.push_back("dawn"), hour_names.push_back(L("Dawn"));
        weathers.insert(weathers.end(), {"blizzard", "leaves", "clouds"});
        weather_names.insert(weather_names.end(), {L("Blizzard"), L("Autumn leaves"), L("Passing clouds")});
    }
    choice_row(L("Time of day"), L("Outdoors and in the matches. Default: the game's own hour, nothing changes. Dynamic: a whole day goes by in 24 minutes. Needs 3D resolution ×2, seen once this menu is closed."),
               "video", "sky_time", hours, hour_names);
    choice_row(L("Weather"), L("Outdoors and in the matches. Default: the game's own weather, nothing changes. Dynamic: another one every ten minutes. Needs 3D resolution ×2, seen once this menu is closed."),
               "video", "sky_weather", weathers, weather_names);
    toggle_row(L("Follow the season"), L("For the dynamic weather: snow in winter only, cherry blossom in spring only. Off: all of them, all year."),
               "video", "sky_seasons", get("video", "sky_weather") != "changing");
    if (!g_session.options.trials) return;
    choice_row(L("Lighting"), L("Soft shadows where things touch, and the sun on the walls outdoors. From 3D resolution ×2 on. Seen once this menu is closed."),
               "video", "lighting", {"game", "soft", "full"}, {L("As in the game"), L("Soft shadows"), L("Shadows and sun")});
    if (g_session.options.ground_marks)
        toggle_row(L("Marks on the pitch"), L("The special techniques burn, freeze or tear the pitch for half a minute, from 3D resolution ×2 on. The match does not change."),
                   "video", "ground_marks");
}

// A text of the menu with another game's name in it.
std::string with_name(const char* format, const std::string& name) {
    std::string text(std::strlen(format) + name.size() + 1, '\0');
    text.resize(size_t(std::max(0, std::snprintf(text.data(), text.size(), format, name.c_str()))));
    return text;
}

// The train between IE1 and IE2: what is missing is said here, as the game's station stays empty without it.
void train_rows() {
    section(L("TRAVEL"));
    const SettingsOptions::Train& train = g_session.options.train;
    if (!train.line) return missing_row(L("Train between the two games"), L("Off"));
    toggle_row(L("Train between the two games"),
               L("At the station, an agent takes you to the other game, and back. Your game is saved before the train leaves."),
               "game", "station", train.forced);
    if (train.forced) return note(L("You came by train: it runs until you close both games."));
    if (!train.prepared) return note(with_name(L("%s is missing: add its cartridge in the launcher."), train.other).c_str());
    if (!train.saved) return note(with_name(L("%s has no save yet: start a game there first."), train.other).c_str());
    const bool on = get_bool("game", "station");
    if (on && train.failed) {
        note(L("The train cannot run with the mods in use."));
    } else if (on != train.running) {
        note(L("Restart the game for this change. Quick saves made with the train and without it are kept apart."));
    } else if (on && !train.open) {
        note(with_name(L("In your save of %s, the station is still closed: go on with the story there."), train.other).c_str());
    }
}

void game_page() {
    // Online (fair play): the difficulty, fast forward and rewind are off, so their settings are not shown.
    const bool solo = !g_session.options.online;
    if (solo) {
        section(L("MATCH"), true);
        if (g_session.options.match_difficulty) match_difficulty_row();
        else missing_row(L("Match difficulty"), L("Normal"));
        if (g_session.options.trials)
            toggle_row(L("Match statistics"),
                       L("A card with the match's statistics after the final whistle; they are also in this menu during a match."),
                       "ui", "match_stats");
    }
    section(L("COMFORT"), !solo);
    text_speed_row();
    if (solo) speed_rows();
    atmosphere_rows();
    if (solo && g_session.options.trials) train_rows(), general_speedrun();
    // No Discord setting: the presence is always on (the owner's choice, 2026-12-10).
    section(L("LANGUAGE"));
    choose_language([](const auto& names, int now) { return list_row(L("Menu language"), L("Also at the top of every page."), "language", names, now); });
    missing_row(L("Game language"), L("The cartridge's"));
}

// --- Mods ------------------------------------------------------------------------------------

const ModSettings* shown_mod() {
    for (const ModSettings& mod : g_session.options.mods) {
        if (mod.enabled && mod.name == g_panel.mod) return &mod;
    }
    return nullptr;
}

void mods_page() {
    if (const ModSettings* mod = shown_mod()) {
        section(L("OPTIONS"), true);
        for (const ModSetting& setting : mod->settings) {
            std::vector<std::string> labels;
            int chosen = -1;
            const std::string current = mod_setting_get(*g_session.config, mod->key, setting);
            for (size_t i = 0; i < setting.choices.size(); i++) {
                labels.push_back(setting.choices[i].label.get());
                if (setting.choices[i].id == current) chosen = int(i);
            }
            const std::string& hint = setting.hint.get();
            ImGui::PushID(setting.id.c_str());
            const int pressed = list_row(setting.label.get().c_str(), hint.c_str(), "choice", labels, chosen);
            if (pressed >= 0) {
                mod_setting_set(*g_session.config, mod->key, setting.id, setting.choices[size_t(pressed)].id);
                commit();
            }
            ImGui::PopID();
        }
        return;
    }
    g_panel.mod.clear();
    section(L("MODS IN USE"), true);
    int listed = 0;
    const char *open_label = L("Options"), *no_options = L("No options");
    for (const ModSettings& mod : g_session.options.mods) {
        if (!mod.enabled) continue;
        listed++;
        // Like the launcher's mod rows (.mod-row): the mods icon on a light tile, the name and
        // its version, the description below, then Options.
        char count[64];
        if (mod.settings.size() == 1) {
            std::snprintf(count, sizeof count, "%s", L("1 option"));
        } else {
            std::snprintf(count, sizeof count, L("%d options"), int(mod.settings.size()));
        }
        const bool none = mod.settings.empty();
        const std::string desc = mod.description.empty() && !none ? std::string(count) : mod.description;
        ImGui::PushID(mod.name.c_str());
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float button_w = none ? text_size(g_fonts.text, 12, no_options).x + U(8) : sk_width(open_label, "sliders", SkSize::Sm);
        const float tile = U(40), text_x = p.x + tile + U(14);
        const float text_w = std::max(U(40), width - (text_x - p.x) - button_w - U(24));
        std::string title = mod.name;
        const ImVec2 ns = text_size(g_fonts.label, 15, title.c_str());
        const ImVec2 ds = desc.empty() ? ImVec2(0, 0) : text_size(g_fonts.text, 12, desc.c_str(), text_w);
        const float height = std::max(U(62), ns.y + ds.y + U(16));
        const float cy = p.y + height / 2;
        fill(dl, ImVec2(p.x + U(2), cy - tile / 2), ImVec2(p.x + U(2) + tile, cy + tile / 2), kIconSkew, rgba(58, 208, 255, 0.1f),
             rgba(58, 208, 255, 0.1f), -1, U(3));
        icon(dl, "mods", ImVec2(p.x + U(2) + tile / 2, cy), U(20), kIconBlue, rgba(11, 28, 70));
        const float ty = cy - (ns.y + ds.y) / 2;
        text_at(dl, g_fonts.label, 15, ImVec2(text_x, ty), kInk, title.c_str());
        if (!mod.version.empty()) {
            const std::string v = "v" + mod.version;
            text_at(dl, g_fonts.label, 12, ImVec2(text_x + ns.x + U(10), ty + (ns.y - text_size(g_fonts.label, 12, v.c_str()).y) / 2),
                    kMute, v.c_str());
        }
        text_at(dl, g_fonts.text, 12, ImVec2(text_x, ty + ns.y), kMute, desc.c_str(), text_w);
        ImGui::SetCursorScreenPos(ImVec2(p.x + width - button_w - U(4), cy - U(15)));
        if (none) {
            text_at(dl, g_fonts.text, 12, ImVec2(p.x + width - button_w, cy - text_size(g_fonts.text, 12, no_options).y / 2), kMute, no_options);
        } else if (sk(open_label, "sliders", Tone::Glass, SkSize::Sm)) {
            g_panel.mod = mod.name;
            g_panel.focus_page = true;
        }
        dl->AddLine(ImVec2(p.x, p.y + height - 0.5f), ImVec2(p.x + width, p.y + height - 0.5f), kLine, 1);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + height));
        ImGui::Dummy(ImVec2(width, 0));
        ImGui::PopID();
    }
    if (listed == 0) {
        note(L("No mod in use. Mods are added and turned on in the launcher."));
    }
}

// --- Savestates ------------------------------------------------------------------------------

ImTextureRef as_texture_ref(SDL_Texture* texture) { return ImTextureRef(ImTextureID(intptr_t(texture))); }

// A picture that may be rewritten while the game runs: loaded again when its file changes.
SDL_Texture* fresh_texture(const std::string& path) {
    if (!g_renderer) return nullptr;
    std::error_code ec;
    const auto when = std::filesystem::last_write_time(utf8_path(path), ec);
    if (ec) return nullptr;
    auto& entry = g_fresh_textures[path];
    if (entry.second && entry.first == when) return entry.second;
    if (entry.second) SDL_DestroyTexture(entry.second);
    entry = {when, nullptr};
    if (SDL_Surface* surface = SDL_LoadPNG(path.c_str())) {
        entry.second = SDL_CreateTextureFromSurface(g_renderer, surface);
        SDL_DestroySurface(surface);
        if (entry.second) SDL_SetTextureScaleMode(entry.second, SDL_SCALEMODE_LINEAR);
    }
    return entry.second;
}

// The names of the keyboard keys bound to a shortcut, joined by " / " ("" when none).
std::string bound_keys(const char* key) {
    std::string out;
    for (const std::string& item : list_items(get("keyboard", key))) out += (out.empty() ? "" : " / ") + key_label(item);
    return out;
}

// For tests (NTR_UI_PAGE=states-load / states-delete): the confirmation of loading or
// deleting the first slot with a state is open.
int g_test_ask = 0;  // 1 load, 2 delete

// A card per slot (its picture, where and when, Save and Load, and a bin to delete it). Saving
// over a slot, loading one (the game since then is lost) and deleting one ask first.
void states_page(const std::vector<StateSlot>& slots, const std::string& state_mods, PauseAction& action, int& slot) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImU32 empty[2] = {!g_look ? rgba(27, 47, 94) : orange_look() ? kEmberDeep : g_look->empty[0], !g_look ? rgba(13, 24, 56) : orange_look() ? kEmberList : g_look->empty[1]};
    const float width = ImGui::GetContentRegionAvail().x;
    // On a small screen the letters stop shrinking before the cards do: wider cards, taller words.
    const bool tight = text_px(g_fonts.text, 12) > U(12) * 1.15f * 1.25f * line_per_em(g_fonts.text);
    const float press = tight ? 44.0f : metrics(SkSize::Sm).height;  // a finger
    const float buttons = sk_width(L("Save"), "save", SkSize::Sm) + sk_width(L("Load"), "refresh", SkSize::Sm) + U(32);
    int columns = width < U(520) ? 2 : 3;
    while (tight && columns > 1 && (width - U(14) * float(columns - 1)) / float(columns) < buttons) columns--;
    const float sub_y = std::max(U(28), U(8) + text_size(g_fonts.label, 14, "Ag").y);
    const float words_h = std::max(U(52), sub_y + text_size(g_fonts.text, 12, "Ag").y + U(4));
    const float gap = U(14), card_w = (width - gap * float(columns - 1)) / float(columns);
    float thumb_h = std::floor(card_w * (columns > 1 ? 0.5f : 0.3f)), card_h = thumb_h + words_h + U(14) + U(press);
    // Two rows and the remarks below them that miss the panel by little: smaller pictures rather than a bar.
    if (const float over = 2 * (card_h + gap) + U(88) - ImGui::GetContentRegionAvail().y; columns == 3 && over > 0 && over < U(130))
        thumb_h -= std::ceil(over / 2), card_h -= std::ceil(over / 2);
    static int asked = 0;  // the slot whose replacement, loading or deletion is being confirmed
    enum Ask { kNone, kReplace, kLoad, kDelete };
    Ask ask_now = kNone;
    if (g_test_ask) {
        for (size_t i = 0; i < slots.size() && !ask_now; i++) {
            if (!slots[i].text.empty()) {
                asked = int(i) + 1;
                ask_now = g_test_ask == 1 ? kLoad : kDelete;
            }
        }
        g_test_ask = 0;
    }
    for (size_t i = 0; i < slots.size(); i++) {
        const StateSlot& s = slots[i];
        const int number = int(i) + 1;
        const bool chosen = number == slot;
        const int col = int(i) % columns, row = int(i) / columns;
        const ImVec2 lo(origin.x + float(col) * (card_w + gap), origin.y + float(row) * (card_h + gap));
        const ImVec2 hi(lo.x + card_w, lo.y + card_h);
        // Slightly rounded corners (owner, 2026-12-11), the frame of the chosen card included.
        const float round = orange_look() ? 0 : U(g_look ? 8 : 3.5f);
        const ImU32 ground = g_look ? g_look->card : rgba(6, 16, 44, 0.72f);
        dl->AddRectFilled(lo, hi, ground, round);
        // The picture, cropped to the card ("cover").
        const ImVec2 t_lo(lo.x, lo.y), t_hi(hi.x, lo.y + thumb_h);
        SDL_Texture* picture = s.thumbnail.empty() ? nullptr : fresh_texture(s.thumbnail);
        if (picture) {
            float tw = 0, th = 0;
            SDL_GetTextureSize(picture, &tw, &th);
            const float shown = ((t_hi.x - t_lo.x) / (t_hi.y - t_lo.y)) / (tw / th);  // fraction of the height
            const float v0 = (1 - std::min(1.0f, shown)) / 2;
            dl->AddImageRounded(as_texture_ref(picture), t_lo, t_hi, ImVec2(0, v0), ImVec2(1, 1 - v0), IM_COL32_WHITE, round,
                                ImDrawFlags_RoundCornersTop);
        } else {
            const int first = dl->VtxBuffer.Size;
            dl->AddRectFilled(t_lo, t_hi, empty[0], round, ImDrawFlags_RoundCornersTop);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, t_lo, ImVec2(t_hi.x, t_lo.y), empty[0], empty[1]);
            icon(dl, "save", ImVec2((t_lo.x + t_hi.x) / 2, (t_lo.y + t_hi.y) / 2), U(28), g_look ? faded(g_look->mute, 0.6f) : rgba(90, 111, 154, 0.6f), g_look ? empty[0] : rgba(20, 34, 72), g_look ? 0 : kIconSkew);
        }
        dl->AddRectFilledMultiColor(ImVec2(t_lo.x, t_hi.y - U(26)), t_hi, faded(ground, 0), faded(ground, 0),
                                    g_look ? ground : rgba(6, 16, 44, 0.8f), g_look ? ground : rgba(6, 16, 44, 0.8f));
        // Its number, in a slanted tag (yellow for the slot the shortcuts use).
        const std::string num = std::to_string(number);
        const ImVec2 ns = text_size(g_fonts.heavy, 13, num.c_str());
        const ImU32 tag = orange_look() ? kEmberLine : g_look && g_look->theme == PageTheme::VictoryDark ? rgba(6, 14, 40, 0.85f) : rgba(6, 16, 44, 0.85f);
        const ImVec2 n_lo(lo.x + U(10), lo.y + U(8)), n_hi(n_lo.x + ns.x + U(16), n_lo.y + U(22));
        fill(dl, n_lo, n_hi, g_look ? 0 : kSkew, chosen ? kYellow : tag, chosen ? kYellow : tag, -1, U(3));
        text_at(dl, g_fonts.heavy, 13, ImVec2(n_lo.x + U(8), (n_lo.y + n_hi.y - ns.y) / 2), chosen ? rgba(10, 20, 50) : IM_COL32_WHITE,
                num.c_str());
        // Where, then when.
        char numbered[64];
        std::snprintf(numbered, sizeof numbered, L("Quick save %d"), number);
        const std::string title = !s.place.empty() ? s.place : s.text.empty() ? std::string(L("Empty")) : std::string(numbered);
        const std::string sub = s.text.empty() ? L("Nothing saved here yet") : s.text;
        dl->PushClipRect(lo, ImVec2(hi.x - U(10), hi.y), true);
        text_at(dl, g_fonts.label, 14, ImVec2(lo.x + U(12), lo.y + thumb_h + U(8)), s.text.empty() ? kMute : kInk, title.c_str());
        // A long translation is drawn smaller rather than cut.
        const float sub_px = text_px(g_fonts.text, 12), sub_w = text_size(g_fonts.text, 12, sub.c_str()).x;
        dl->AddText(g_fonts.text, sub_px * std::clamp((hi.x - lo.x - U(24)) / std::max(sub_w, 1.0f), 0.75f, 1.0f),
                    ImVec2(lo.x + U(12), lo.y + thumb_h + sub_y), kMute, sub.c_str());
        dl->PopClipRect();
        // The buttons.
        ImGui::PushID(number);
        // The two buttons share the width by the length of their labels (between 40 and 60 %),
        // so a long word ("Sauvegarder") keeps a readable size next to a short one.
        const float pair = card_w - U(24) - U(8), by = hi.y - U(12) - U(press);
        const float ws = sk_width(L("Save"), "save", SkSize::Sm), wl = sk_width(L("Load"), "refresh", SkSize::Sm);
        const float bw = pair * std::clamp(ws / (ws + wl), 0.4f, 0.6f), lw = pair - bw;
        ImGui::SetCursorScreenPos(ImVec2(lo.x + U(14), by));
        if (sk(L("Save"), "save", chosen ? Tone::On : Tone::Glass, SkSize::Sm, bw, false, nullptr, press)) {
            if (s.text.empty()) {
                action = PauseAction::SaveState;
                slot = number;
            } else {
                asked = number;
                ask_now = kReplace;
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(lo.x + U(14) + bw + U(8), by));
        ImGui::BeginDisabled(!s.loadable);
        if (sk(L("Load"), "refresh", Tone::Glass, SkSize::Sm, lw, false, nullptr, press)) {
            asked = number;
            ask_now = kLoad;
        }
        ImGui::EndDisabled();
        // The bin, in the picture's top-right corner, on a slot that holds something.
        if (!s.text.empty()) {
            const float side = U(26);
            const ImVec2 b_lo(hi.x - U(8) - side, lo.y + U(8)), b_hi(hi.x - U(8), lo.y + U(8) + side);
            ImGui::SetCursorScreenPos(b_lo);
            if (ImGui::InvisibleButton("##delete", ImVec2(side, side), kNavButton)) {
                asked = number;
                ask_now = kDelete;
            }
            const bool hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused();
            dl->AddRectFilled(b_lo, b_hi, hovered ? rgba(200, 50, 60, 0.9f) : rgba(6, 16, 44, 0.85f), U(3));
            dl->AddRect(b_lo, b_hi, hovered ? rgba(255, 140, 150, 0.8f) : rgba(120, 190, 255, 0.3f), U(3), 0, U(1));
            icon(dl, "trash", ImVec2((b_lo.x + b_hi.x) / 2, (b_lo.y + b_hi.y) / 2), U(15), IM_COL32_WHITE,
                 hovered ? rgba(200, 50, 60) : rgba(6, 16, 44));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", L("Erase this quick save"));
        }
        ImGui::PopID();
        dl->AddRect(lo, hi, g_look ? chosen ? orange_look() ? kDsChosen : g_look->on : g_look->field_edge : chosen ? rgba(255, 211, 77, 0.6f) : rgba(120, 190, 255, 0.22f), round, 0, U(g_look && chosen ? 2 : 1));
    }
    const int rows = (int(slots.size()) + columns - 1) / columns;
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + float(rows) * (card_h + gap) - gap));
    ImGui::Dummy(ImVec2(width, 0));
    std::string remark = L("A quick save keeps the game exactly as it is. It does not replace the game's own save.");
    const std::string save_keys = bound_keys("save_state"), load_keys = bound_keys("load_state");
    if (!same(get("video", "layout"), "phone") && !save_keys.empty() && !load_keys.empty()) {
        remark += std::string(" ") + L("During the game: ") + save_keys + " " + L("saves") + ", " +
                  load_keys + " " + L("loads (the yellow slot).");
    }
    note(remark.c_str());
    // Each set of mods that changes the game's files has its own slots (savestate.cpp).
    if (state_mods.empty()) {
        note(L("These slots are the game's without mods. Mods that change the game's files have their own slots, which come back when the same mods are on again."));
    } else {
        const char* format = L("These slots go with the mods in use: %s. Other mods have their own slots; these come back when the same mods are on again.");
        std::vector<char> text(std::strlen(format) + state_mods.size() + 1);
        std::snprintf(text.data(), text.size(), format, state_mods.c_str());
        note(text.data());
    }

    if (ask_now == kReplace) ImGui::OpenPopup("##replace");
    if (ask_now == kLoad) ImGui::OpenPopup("##load");
    if (ask_now == kDelete) ImGui::OpenPopup("##delete");
    char question[200];
    std::snprintf(question, sizeof question, L("Replace the quick save in slot %d?"), asked);
    if (ask_dialog("##replace", L("Replace"), question, L("Replace"), false)) {
        action = PauseAction::SaveState;
        slot = asked;
    }
    std::snprintf(question, sizeof question, L("Load the quick save in slot %d? Where you are now in the game is lost unless you saved it."), asked);
    if (ask_dialog("##load", L("Load"), question, L("Load"), true)) {
        action = PauseAction::LoadState;
        slot = asked;
    }
    std::snprintf(question, sizeof question, L("Erase the quick save in slot %d? This cannot be undone. The game's own save is not touched."), asked);
    if (ask_dialog("##delete", L("Erase"), question, L("Erase"), true)) {
        action = PauseAction::DeleteState;
        slot = asked;
    }
}

// The Photo page (Solo): photo mode and the last goal's replay, with their settings
// ([photo] of the .ini file; host.cpp runs them once the menu is closed).
void photo_page(const SettingsOptions& options, PauseAction& action) {
    section(L("PHOTO MODE"), true);
    note(L("The game stops and you move the camera freely around the 3D scene, then save the picture."));
    ImGui::Dummy(ImVec2(1, U(6)));
    if (sk(L("Open photo mode"), "play", Tone::Glass, SkSize::Md)) action = PauseAction::PhotoMode;
    choice_row(L("Photo size"), L("Times the 3D resolution of the Display page (at most ×16)."), "photo", "size",
               {"1", "2", "3", "4"}, {"×1", "×2", "×3", "×4"});
    note(L("Photos go to the screenshots folder, shown in the launcher's gallery."));

    section(L("GOAL REPLAY"));
    note(L("After a goal in a match, watch the last seconds again in slow motion, with the free camera; then the match goes on exactly where it was."));
    const bool can = options.replay_unavailable.empty();
    ImGui::BeginDisabled(!can);
    ImGui::Dummy(ImVec2(1, U(6)));
    if (sk(L("Watch the last goal again"), "play", Tone::Glass, SkSize::Md)) action = PauseAction::GoalReplay;
    ImGui::EndDisabled();
    if (!can) note(options.replay_unavailable.c_str());
    toggle_row(L("Offer the replay after each goal"), L("A notice for 5 seconds: press the replay shortcut to watch it."),
               "photo", "replay_offer");
    choice_row(L("Replay speed"), L("Slow motion is silent."), "photo", "replay_speed", {"100", "50", "25"},
               {"100 %", "50 %", "25 %"});
    choice_row(L("Start before the goal"), L("Seconds; the replay needs rewind (Game page)."), "photo", "replay_seconds",
               {"6", "10", "15"}, {"6 s", "10 s", "15 s"});
}

// ===========================================================================================
// The pause screen
// ===========================================================================================

struct NavEntry {
    Page page;
    size_t caller = 0;
    std::string label;
    std::string icon;
    const char* group = nullptr;  // the title over it, on the first of a group
};

std::vector<NavEntry> nav_entries(const SettingsOptions& options) {
    std::vector<NavEntry> entries;
    // Online (fair play): no savestates and no mods; their pages are not listed at all.
    if (!options.online) entries.push_back({Page::States, 0, L("Quick saves"), "save", L("GAME")});
    entries.push_back({Page::Game, 0, L("Game"), "sliders", L("SETTINGS")});
    entries.push_back({Page::Display, 0, L("Display"), "monitor"});
    entries.push_back({Page::Sound, 0, L("Sound"), "speaker"});
    entries.push_back({Page::Controls, 0, L("Controls"), "pad"});
    entries.push_back({Page::Accessibility, 0, L("Accessibility"), "eye"});
    const size_t more = entries.size();
    for (size_t i = 0; i < options.extra_pages.size(); i++) {
        entries.push_back({Page::Caller, i, options.extra_pages[i].name, options.extra_pages[i].icon});
    }
    if (!options.online) entries.push_back({Page::Mods, 0, L("Mods"), "mods"});
    if (!options.online && options.photo_available) entries.push_back({Page::Photo, 0, L("Photo"), "play"});
    if (more < entries.size()) entries[more].group = L("EXTRAS");
    return entries;
}

bool is_current(const NavEntry& e) { return g_panel.page == e.page && (e.page != Page::Caller || g_panel.caller_page == e.caller); }

void go_to(const NavEntry& e) {
    g_panel.page = e.page;
    g_panel.caller_page = e.caller;
    g_panel.mod.clear();
    g_pending.active = false;
}

// The page's title, its subtitle, and what "Restore this page" puts back.
struct PageHead {
    std::string title, subtitle;
    std::vector<std::string> sections, keys;
};

PageHead page_head(const SettingsOptions& options) {
    PageHead h;
    switch (g_panel.page) {
        case Page::States:
            h.title = L("Quick saves");
            h.subtitle = L("Come back to this exact moment later");
            if (!options.state_mods.empty()) {  // these slots belong to the mods in use
                const char* format = L("Slots of the mods in use: %s");
                std::vector<char> text(std::strlen(format) + options.state_mods.size() + 1);
                std::snprintf(text.data(), text.size(), format, options.state_mods.c_str());
                h.subtitle = text.data();
            }
            break;
        case Page::Photo:
            h.title = L("Photo & replays");
            h.subtitle = L("Stop the action and see it from any angle");
            h.sections = {"photo"};
            break;
        case Page::Caller:
            h.title = options.extra_pages[g_panel.caller_page].name;
            break;
        case Page::Display:
            h.title = L("Display");
            h.subtitle = L("Everything applies right away");
#ifdef __ANDROID__
            h.sections = {"video", "touch"};  // touch controls are on the mobile Display page
#else
            h.sections = {"video"};
#endif
            break;
        case Page::Sound:
            h.title = L("Sound");
            h.subtitle = L("The game's volume");
            h.sections = {"audio"};
            break;
        case Page::Controls:
            h.title = L("Controls");
            h.subtitle = L("The DS buttons and the port's shortcuts");
            h.sections = {"keyboard", "gamepad"};
            h.keys = {"ui.button_icons", "game.button_play"};
            break;
        case Page::Game:
            h.title = L("Game");
            h.subtitle = L("Matches, comfort and language");
            h.keys = {"game.fast_forward_speed", "game.rewind", "game.rewind_seconds", "game.match_difficulty", "game.text_speed",
                      "video.sky_time", "video.sky_weather", "video.sky_seasons", "video.lighting", "video.ground_marks", "game.station", "ui.match_stats", "ui.speedrun_timer", "ui.speedrun_corner"};
            break;
        case Page::Accessibility:
            h.title = L("Accessibility");
            h.subtitle = L("Menus, colours and keys");
            h.sections = {"accessibility"};
            break;
        case Page::Mods:
            if (const ModSettings* mod = shown_mod()) {
                h.title = mod->name;
                h.subtitle = mod->version.empty() ? "" : "v" + mod->version;
            } else {
                h.title = L("Mods");
                h.subtitle = L("Settings of the mods in use");
            }
            break;
    }
    return h;
}

// The launcher's backdrop over the dimmed game: darker on the left and at the bottom, with
// faint speed lines.
void backdrop(ImDrawList* dl, ImVec2 origin, ImVec2 size) {
    if (g_look) return theme_page(dl, size, g_look->theme, g_u, 0, 0);
    // The frame: dark glass, darker on the left behind the side menu, with faint speed lines,
    // a thin edge and the launcher's cyan-to-blue strip on top.
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    glow(dl, origin, end, 0, rgba(0, 0, 0, 0.6f), U(30), U(8));
    if (g_high_contrast) {  // plain and opaque: nothing of the game behind, no speed lines
        dl->AddRectFilled(origin, end, rgba(0, 0, 0), U(4));
        dl->AddRect(origin, end, rgba(255, 255, 255, 0.85f), U(4), 0, std::max(1.0f, U(1.5f)));
        dl->AddRectFilled(origin, ImVec2(origin.x + size.x * 0.4f, origin.y + U(3)), kYellow);
        return;
    }
    const ImU32 dark = rgba(5, 11, 30, 0.97f), clear = rgba(5, 11, 30, 0.93f);
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(origin, end, dark, U(4));
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, origin, ImVec2(origin.x + size.x * 0.45f, origin.y),
                                                  dark, clear);
    const float lean = 0.53f;  // repeating-linear-gradient(-62deg)
    dl->PushClipRect(origin, end, true);
    for (float x = origin.x - size.y * lean; x < origin.x + size.x * 0.5f; x += U(46)) {
        const float a = 0.04f * std::max(0.0f, 1 - (x - origin.x) / (size.x * 0.5f));
        dl->AddLine(ImVec2(x + size.y * lean, origin.y), ImVec2(x, end.y), rgba(120, 190, 255, a), U(2));
    }
    dl->PopClipRect();
    dl->AddRect(origin, end, rgba(120, 190, 255, 0.22f), U(4), 0, 1.0f);
    const float strip_end = origin.x + size.x * 0.4f;
    const ImVec2 strip[4] = {origin, ImVec2(strip_end, origin.y), ImVec2(strip_end - U(6), origin.y + U(3)), ImVec2(origin.x, origin.y + U(3))};
    const int s0 = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(strip, 4, accent());
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, s0, dl->VtxBuffer.Size, origin, ImVec2(strip_end, origin.y), accent(), accent_end());
}

// The footer (.foot): what the buttons do, then how the settings were saved.
void footer(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float side) {
    if (!g_look) {
        dl->AddRectFilled(lo, hi, rgba(3, 7, 20, 0.72f), U(4), ImDrawFlags_RoundCornersBottom);
        dl->AddLine(lo, ImVec2(hi.x, lo.y), rgba(120, 190, 255, 0.18f), 1);
        const ImVec2 strip[4] = {ImVec2(hi.x - U(300) + U(4), lo.y), ImVec2(hi.x, lo.y), ImVec2(hi.x, lo.y + U(2)),
                                 ImVec2(hi.x - U(300), lo.y + U(2))};
        const int first = dl->VtxBuffer.Size;
        dl->AddConvexPolyFilled(strip, 4, kBlue);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, strip[3], strip[1], accent_end(), accent());
    }
    const ImU32 ink = orange_look() ? IM_COL32_WHITE : kMute;

    const float cy = (lo.y + hi.y) / 2;
    float x = lo.x + side;
    const bool pad = pad_hints();
    const Family family = family_of(connected_pad());
    auto label = [&](const char* text) {
        const ImVec2 ts = text_size(g_fonts.label, 12.5f, text);
        text_at(dl, g_fonts.label, 12.5f, ImVec2(x, cy - ts.y / 2), ink, text);
        x += ts.x + U(22);
    };
    if (g_pending.active) {
        label(g_pending.gamepad ? L("Press a button or move a stick")
                                : L("Press a key"));
        x += draw_key(dl, x, cy, L("Esc")) + U(7);
        label(L("Cancel"));
    } else if (pad) {
        draw_dpad(dl, ImVec2(x + U(11), cy), -1);
        x += U(29);
        label(L("Choose"));
        draw_face(dl, ImVec2(x + U(11), cy), family, 0);
        x += U(29);
        label(L("Change"));
        draw_face(dl, ImVec2(x + U(11), cy), family, 1);
        x += U(29);
        label(L("Back"));
        const bool ps = family == Family::PlayStation, nin = family == Family::Nintendo;
        x += draw_pill(dl, x, cy, ps ? "L1" : nin ? "L" : "LB") + U(4);
        x += draw_pill(dl, x, cy, ps ? "R1" : nin ? "R" : "RB") + U(7);
        label(L("Pages"));
    } else if (same(get("video", "layout"), "phone")) {
        label(L("Touch and swipe to change settings"));
    } else {
        x += draw_key(dl, x, cy, "↑") + U(4);
        x += draw_key(dl, x, cy, "↓") + U(7);
        label(L("Choose"));
        x += draw_key(dl, x, cy, L("Enter")) + U(7);
        label(L("Change"));
        std::string menu_keys = bound_keys("menu");
        if (menu_keys.empty()) menu_keys = L("Esc");
        x += draw_key(dl, x, cy, menu_keys.c_str()) + U(7);
        label(L("Resume"));
    }
    // What a new binding took from another action, whatever part of the page shows.
    const bool taken = g_panel.page == Page::Controls && !g_pending.active && !g_pending.notice.empty();
    const char* status = g_session.write_failed ? L("Could not write the settings file") : g_pad_gone ? L("Gamepad unplugged") : taken ? g_pending.notice.c_str() : L("Saved automatically");
    const ImVec2 ss = text_size(g_fonts.text, 12, status);
    if (x + ss.x < hi.x - side) {
        text_at(dl, g_fonts.text, 12, ImVec2(hi.x - side - ss.x, cy - ss.y / 2), g_session.write_failed || g_pad_gone ? rgba(255, 120, 120) : taken ? orange_look() ? IM_COL32_WHITE : title_ink() : ink,
                status);
    }
}

// For tests, read once (NTR_UI_SCROLL scrolls the page, see pause_menu): NTR_UI_PAGE=states|states-load|states-delete|achievements|display|sound|controls|controls-gamepad|
// game|accessibility|mods (with NTR_UI_MOD, that mod's options).
void apply_test_page() {
    static bool applied = false;
    if (applied) return;
    applied = true;
    const char* env = std::getenv("NTR_UI_PAGE");
    const std::string page = env ? env : "";
    if (page == "states-load") g_test_ask = 1;
    if (page == "states-delete") g_test_ask = 2;
    if (page == "achievements") g_panel.page = Page::Caller;
    if (page.rfind("caller:", 0) == 0) {  // the caller's page N (0 achievements, then Match, Speedrun)
        g_panel.page = Page::Caller;
        g_panel.caller_page = size_t(std::atoi(page.c_str() + 7));
    }
    if (page == "display") g_panel.page = Page::Display;
    if (page == "sound") g_panel.page = Page::Sound;
    if (page.rfind("controls", 0) == 0) {
        g_panel.page = Page::Controls;
        g_panel.view_chosen = true;
        g_panel.gamepad_view = page == "controls-gamepad";
    }
    if (page == "game") g_panel.page = Page::Game;
    if (page == "accessibility") g_panel.page = Page::Accessibility;
    if (page == "mods") g_panel.page = Page::Mods;
    if (page == "photo") g_panel.page = Page::Photo;
    if (const char* mod = std::getenv("NTR_UI_MOD")) g_panel.mod = mod;
}

// The output pixels per logical unit, between begin_overlay_frame and end_overlay_frame.
float g_overlay_scale = 1;

// An ISO 8601 time ("2026-10-29T14:03:12-03:00") in the language's own date format, without the
// seconds: "29/10/2026 14:03" in French, "2026-10-29 14:03" in English.
std::string short_date(const std::string& iso) {
    if (iso.size() < 16) return iso;
    const std::string format = L("%Y-%m-%d %H:%M:%S");
    std::string out;
    for (size_t i = 0; i < format.size() && format[i] != ' '; i++) {
        const char next = format[i] == '%' && i + 1 < format.size() ? format[++i] : 0;
        if (next == 'Y') out += iso.substr(0, 4);
        else if (next == 'm') out += iso.substr(5, 2);
        else if (next == 'd') out += iso.substr(8, 2);
        else out += next ? next : format[i];
    }
    return out + " " + iso.substr(11, 5);
}

// An achievement's icon in a `size` square at `pos`, greyed out while locked; the lock icon
// when there is none.
void achievement_icon(ImDrawList* dl, SDL_Texture* texture, ImVec2 pos, float size, bool unlocked, float alpha = 1) {
    const ImVec2 end(pos.x + size, pos.y + size);
    if (!texture) {
        dl->AddRectFilled(pos, end, faded(rgba(255, 255, 255, 0.06f), alpha));
        dl->AddRect(pos, end, faded(rgba(120, 190, 255, 0.22f), alpha));
        icon(dl, "lock", ImVec2(pos.x + size / 2, pos.y + size / 2), size * 0.45f, faded(kMute, alpha), rgba(10, 26, 66));
        return;
    }
    const ImVec4 tint = unlocked ? ImVec4(1, 1, 1, alpha) : ImVec4(0.45f, 0.45f, 0.45f, 0.55f * alpha);
    dl->AddImage(as_texture_ref(texture), pos, end, ImVec2(0, 0), ImVec2(1, 1), ImGui::GetColorU32(tint));
    dl->AddRect(pos, end, faded(unlocked ? rgba(255, 211, 77, 0.7f) : rgba(120, 190, 255, 0.22f), alpha));
}

bool ui_verbose_logs() {
    static const bool enabled = [] {
        auto is_on = [](const char* name) {
            const char* v = std::getenv(name);
            return v && *v && std::strcmp(v, "0") != 0;
        };
        return is_on("NTR_LOG_DETAIL") || is_on("NTR_DIAGNOSTIC") || is_on("NTR_PACING_LOG");
    }();
    return enabled;
}

// Loads a PNG as a texture for `renderer`, cached after the first call; nullptr if unreadable.
SDL_Texture* png_texture(SDL_Renderer* renderer, const std::string& path) {
    if (const auto found = g_png_textures.find(path); found != g_png_textures.end()) return found->second;
    SDL_Texture*& texture = g_png_textures[path];
    if (path.empty() || !renderer) return nullptr;
    SDL_Surface* surface = SDL_LoadPNG(path.c_str());
    if (!surface) {
        if (ui_verbose_logs()) {
            const char* detail = SDL_GetError();
            NTR_LOG("[ui] skipping icon %s (%s)\n", path.c_str(), (detail && *detail) ? detail : "unreadable");
        } else {
            NTR_LOG("[ui] skipping unreadable icon %s\n", path.c_str());
        }
        return nullptr;
    }
    texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_DestroySurface(surface);
    if (texture) SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    return texture;
}

}  // namespace

// ===========================================================================================
// Context and frames
// ===========================================================================================

void init(SDL_Window* window, SDL_Renderer* renderer, float scale) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    // Gamepad B / Circle is handled by pause_menu (back from page to tab, or resume from sidebar)
    // and ask_dialog (close modal): do not let ImGui's NavCancel clear g.NavId beforehand.
    io.ConfigNavEscapeClearFocusItem = false;
    io.ConfigNavEscapeClearFocusWindow = false;
    apply_style(scale);
    load_fonts(scale);
    g_renderer = renderer;
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);
    gamepads_changed();
}

// Every gamepad moves the menu, as in the game, not only the first one connected. The list is read again.
void gamepads_changed() {
    if (ImGui::GetCurrentContext() && ImGui::GetIO().BackendPlatformUserData)
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll);
}

ImFont* bold_font() { return g_fonts.bold; }

void set_accessibility(float ui_scale, bool high_contrast) {
    g_ui_scale = std::clamp(ui_scale, 0.75f, 2.0f);
    if (high_contrast == g_high_contrast) return;
    g_high_contrast = high_contrast;
    kInk = high_contrast ? rgba(255, 255, 255) : rgba(234, 241, 255);
    kMute = high_contrast ? rgba(226, 233, 246) : rgba(159, 180, 220);
    kSkInk = high_contrast ? rgba(255, 255, 255) : rgba(207, 224, 255);
    kLine = high_contrast ? rgba(255, 255, 255, 0.4f) : rgba(120, 190, 255, 0.1f);
    if (ImGui::GetCurrentContext()) {
        ImGuiStyle& style = ImGui::GetStyle();
        style.Colors[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(kInk);
        style.Colors[ImGuiCol_TextDisabled] = ImGui::ColorConvertU32ToFloat4(kMute);
        style.Colors[ImGuiCol_PopupBg] = high_contrast ? ImVec4(0, 0, 0, 1) : ImVec4(0.024f, 0.063f, 0.173f, 0.96f);
    }
}

void shutdown() {
    for (auto& [path, entry] : g_fresh_textures) {
        if (entry.second) SDL_DestroyTexture(entry.second);
    }
    g_fresh_textures.clear();
    for (auto& [path, texture] : g_png_textures) {
        if (texture) SDL_DestroyTexture(texture);
    }
    g_png_textures.clear();
    native_kit_forget();
    dialogue_box_forget();
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    g_renderer = nullptr;
}

void process_event(const SDL_Event& ev) { ImGui_ImplSDL3_ProcessEvent(&ev); }

bool last_input_is_gamepad() { return gamepad_used_last(); }
uint32_t held_gamepad() { return gamepad_used_last() ? g_held_pad : 0; }

std::string input_name(const std::string& input, bool gamepad) { return input_label(input, gamepad); }

bool gamepad_gone() { return g_pad_gone; }
void forget_gamepad_gone() { g_pad_gone = false; }

void track_input_device(const SDL_Event& ev) {
    constexpr int kPushed = 16000;  // of 32767: a stick or trigger used, not resting or drifting
    if (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_GAMEPAD_ADDED ||
        ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) g_pad_gone = false;
    switch (ev.type) {
        case SDL_EVENT_KEY_DOWN:
            g_last_device = {true, false, 0};
            g_held_pad = 0;
            g_stylus_last = false;
            if (ev.key.key == SDLK_UP || ev.key.key == SDLK_DOWN || ev.key.key == SDLK_LEFT || ev.key.key == SDLK_RIGHT ||
                ev.key.key == SDLK_TAB)
                g_nav_ring = true;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            g_held_pad = 0;
            [[fallthrough]];
        case SDL_EVENT_MOUSE_WHEEL:
            g_nav_ring = false;
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (std::abs(ev.motion.xrel) + std::abs(ev.motion.yrel) > 2) g_nav_ring = false;
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            g_last_device = {true, true, ev.gdevice.which};
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            g_last_device = {true, true, ev.gbutton.which};
            g_held_pad = ev.gbutton.which;
            g_stylus_last = false;
            g_nav_ring = true;
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (std::abs(int(ev.gaxis.value)) > kPushed) g_last_device = {true, true, ev.gaxis.which}, g_held_pad = ev.gaxis.which, g_stylus_last = false, g_nav_ring = true;
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (g_held_pad == ev.gdevice.which) g_held_pad = 0, g_pad_gone = true;
            // Unplugged: another gamepad if one is left (followed_pad), else the keyboard.
            if (g_last_device.gamepad && g_last_device.pad == ev.gdevice.which) {
                g_last_device = {true, false, 0};
                int count = 0;
                SDL_JoystickID* pads = SDL_GetGamepads(&count);
                for (int i = 0; i < count; i++) {
                    if (pads[i] != ev.gdevice.which) {
                        g_last_device = {true, true, pads[i]};
                        break;
                    }
                }
                SDL_free(pads);
            }
            break;
        default:
            break;
    }
}

void begin_frame() {
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    keep_window_keys();
}

void end_frame(SDL_Renderer* renderer) {
    ImGui::Render();
    const ImVec2 framebuffer_scale = ImGui::GetIO().DisplayFramebufferScale;
    SDL_SetRenderScale(renderer, framebuffer_scale.x, framebuffer_scale.y);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    SDL_SetRenderScale(renderer, 1, 1);
}

void begin_overlay_frame(SDL_Renderer* renderer) {
    g_replay_notice_rect.clear();
    int logical_w = 0, logical_h = 0;
    SDL_RendererLogicalPresentation mode;
    SDL_FRect shown{};
    SDL_GetRenderLogicalPresentation(renderer, &logical_w, &logical_h, &mode);
    SDL_GetRenderLogicalPresentationRect(renderer, &shown);
    g_overlay_scale = logical_w > 0 && shown.w > 0 ? shown.w / float(logical_w) : 1;
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    // ImGui works in output pixels over the game's picture; end_overlay_frame's render scale
    // of 1 / g_overlay_scale cancels the logical presentation's.
    ImGuiIO& io = ImGui::GetIO();
    if (logical_w > 0) {
        io.DisplaySize = ImVec2(shown.w, shown.h);
    } else {  // drawn in output pixels (the overlay, single and phone layouts)
        int out_w = 0, out_h = 0;
        if (SDL_GetCurrentRenderOutputSize(renderer, &out_w, &out_h) && out_w > 0) io.DisplaySize = ImVec2(float(out_w), float(out_h));
    }
    io.DisplayFramebufferScale = ImVec2(1, 1);
    ImGui::NewFrame();
    keep_window_keys();
}

void end_overlay_frame(SDL_Renderer* renderer) {
    ImGui::Render();
    SDL_SetRenderScale(renderer, 1 / g_overlay_scale, 1 / g_overlay_scale);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    SDL_SetRenderScale(renderer, 1, 1);
}

// ===========================================================================================
// Binding capture
// ===========================================================================================

bool capturing() { return g_pending.active; }

void capture_event(const SDL_Event& ev) {
    switch (ev.type) {
        case SDL_EVENT_KEY_DOWN:
            if (ev.key.repeat) return;
            if (ev.key.scancode == SDL_SCANCODE_ESCAPE) g_pending.active = false;
            else if (!g_pending.gamepad)
                finish_binding(keys_by_position() ? SDL_GetScancodeName(ev.key.scancode) : SDL_GetKeyName(ev.key.key));
            return;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            if (!g_pending.gamepad) return;
            const std::string name = saved_button_name(ev.gbutton.button);
            if (!name.empty()) finish_binding(name);
            return;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            if (!g_pending.gamepad || std::abs(int(ev.gaxis.value)) <= 20000) return;
            const char* axis = SDL_GetGamepadStringForAxis(SDL_GamepadAxis(ev.gaxis.axis));
            if (!axis) return;
            // A trigger is saved as is; a stick's direction gets its sign.
            const bool trigger = ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || ev.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
            finish_binding(std::string(axis) + (trigger ? "" : ev.gaxis.value > 0 ? "+" : "-"));
            return;
        }
        default:
            return;
    }
}

// ===========================================================================================
// The pause menu
// ===========================================================================================

// The Display page's preview: a part of the game's main screen as the window shows it, pixel for pixel, with the
// settings of the moment; those of when the menu was opened while C, Y / Triangle or the button is held. Drag it, or
// push the right stick, or I J K L, to look elsewhere. It takes no part in the menu's navigation.
struct PreviewView {
    preview::Point at;
    bool placed = false;  // `at` is the player's or the middle of the 3D
};
PreviewView g_view;

// `wide`: over the settings, where the height is scarce: the button goes beside the title.
void preview_panel(ImDrawList* dl, ImVec2 lo, ImVec2 hi, const SettingsOptions::Preview& p, bool keys, bool wide) {
    panel_back(dl, lo, hi);
    const float pad = U(16), inner = hi.x - lo.x - 2 * pad;
    const char* title = L("PREVIEW");
    const ImVec2 ts = text_size(g_fonts.heavy, 12.5f, title);
    text_at(dl, g_fonts.heavy, 12.5f, ImVec2(lo.x + pad, lo.y + U(12)), title_ink(), title);

    // Under the picture: what to know about it, then how to compare.
    const bool pad_used = pad_hints();
    const bool by_processor = on_sdl_gpu() && !same(get("video", "renderer"), "gpu");
    const bool smallest = same(get("video", "resolution_3d"), "1");
    const char* heavy = by_processor
                            ? smallest ? L("Too much for your processor in this scene, even at the smallest size: the game would slow down. Let the graphics card draw the 3D.")
                                       : L("Too much for your processor in this scene: the game would slow down. Choose a smaller 3D resolution, or let the graphics card draw the 3D.")
                        : smallest ? L("Too much for your PC in this scene, even at the smallest size: the game would slow down.")
                                   : L("Too much for your PC in this scene: the game would slow down. Choose a smaller 3D resolution.");
    const char* remark = p.heavy ? heavy
                         : p.now && !p.has_3d
                             ? L("No 3D in this scene: open this page in a town or a match to judge the 3D.")
                         : pad_used ? L("Your game, at its real size. The right stick shows another part.")
                                    : L("Your game, at its real size. Drag the picture to see another part.");
    ImFont* remark_font = p.heavy ? g_fonts.label : g_fonts.text;
    const float remark_size = p.heavy ? 13.5f : 12;
    const ImVec2 rs = text_size(remark_font, remark_size, remark, inner);
    const char* hold = L("Hold to compare with before");
    const float key_w = pad_used ? U(22) : key_width("C");
    const float bottom = hi.y - pad - rs.y;
    text_at(dl, remark_font, remark_size, ImVec2(lo.x + pad, bottom), p.heavy ? title_ink() : kMute, remark, inner);
    const float button_w = std::min(inner - key_w - U(8) - (wide ? ts.x + U(20) : 0), sk_width(hold, nullptr, SkSize::Sm));
    const float hold_x = wide ? hi.x - pad - key_w - U(8) - button_w : lo.x + pad;
    const float hold_y = wide ? lo.y + U(8) : bottom - U(8) - U(30);

    const ImVec2 box_lo(std::floor(lo.x + pad), std::floor(wide ? hold_y + U(30) + U(8) : lo.y + U(12) + ts.y + U(8)));
    const int view_w = std::max(1, int(inner)), view_h = std::max(1, int((wide ? bottom - U(8) : hold_y - U(10)) - box_lo.y));
    if (!g_view.placed && p.now) {
        g_view.at = {p.x, p.y};
        g_view.placed = true;
    }
    const preview::Box part = preview::part(p.w, p.h, view_w, view_h, g_view.at);
    const ImVec2 at(box_lo.x + float((view_w - part.w) / 2), box_lo.y + float((view_h - part.h) / 2));
    const ImVec2 end(at.x + float(part.w), at.y + float(part.h));

    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::SetCursorScreenPos(ImVec2(hold_x, hold_y));
    ImGui::BeginDisabled(!p.before);
    sk(hold, nullptr, Tone::Glass, SkSize::Sm, button_w, false, "##compare");
    bool compare = ImGui::IsItemActive();
    ImGui::EndDisabled();
    const float key_x = hold_x + button_w + U(8), key_y = hold_y + U(15);
    if (pad_used) draw_face(dl, ImVec2(key_x + U(11), key_y), family_of(connected_pad()), 3);
    else draw_key(dl, key_x, key_y, "C");
    if (keys) compare |= ImGui::IsKeyDown(ImGuiKey_C) || ImGui::IsKeyDown(ImGuiKey_GamepadFaceUp);
    compare = compare && p.before;

    if (p.now && part.w > 0 && part.h > 0) {
        SDL_Texture* shown = compare ? p.before : p.now;
        const ImVec2 uv0(float(part.x) / float(p.w), float(part.y) / float(p.h));
        const ImVec2 uv1(float(part.x + part.w) / float(p.w), float(part.y + part.h) / float(p.h));
        dl->AddImage(as_texture_ref(shown), at, end, uv0, uv1);
        ImGui::SetCursorScreenPos(at);
        ImGui::InvisibleButton("##preview", ImVec2(float(part.w), float(part.h)));
        ImVec2 move(0, 0);
        if (ImGui::IsItemActive()) move = ImVec2(-ImGui::GetIO().MouseDelta.x, -ImGui::GetIO().MouseDelta.y);
        if (keys) {
            const float step = U(700) * ImGui::GetIO().DeltaTime;
            auto held = [](ImGuiKey pad_key, ImGuiKey key) {
                return ImGui::IsKeyDown(key) ? 1.0f : ImGui::GetKeyData(pad_key)->AnalogValue;
            };
            move.x += step * (held(ImGuiKey_GamepadRStickRight, ImGuiKey_L) - held(ImGuiKey_GamepadRStickLeft, ImGuiKey_J));
            move.y += step * (held(ImGuiKey_GamepadRStickDown, ImGuiKey_K) - held(ImGuiKey_GamepadRStickUp, ImGuiKey_I));
        }
        if (move.x != 0 || move.y != 0) g_view.at = preview::moved(p.w, p.h, part.w, part.h, g_view.at, move.x, move.y);
        if (p.before) {
            const char* tag = compare ? L("Before") : L("Now");
            const ImVec2 size = text_size(g_fonts.label, 12.5f, tag);
            const ImVec2 t_lo(at.x + U(6), at.y + U(6)), t_hi(t_lo.x + size.x + U(14), t_lo.y + size.y + U(6));
            dl->AddRectFilled(t_lo, t_hi, rgba(6, 14, 40, 0.85f), U(3));
            text_at(dl, g_fonts.label, 12.5f, ImVec2(t_lo.x + U(7), t_lo.y + U(3)), compare ? kYellow : g_look ? IM_COL32_WHITE : kInk, tag);
        }
    }
    dl->AddRect(ImVec2(at.x - 1, at.y - 1), ImVec2(end.x + 1, end.y + 1), rgba(120, 190, 255, 0.35f));
    ImGui::PopItemFlag();
}

bool close_list() {
    if (g_open_list.frame < 0 || g_open_list.frame != ImGui::GetFrameCount()) return false;
    g_open_list.close = true;
    return true;
}

void pause_open_game() {
    g_panel.page = Page::Game;
    g_panel.mod.clear();
}

void pause_open_benchmark() {
    g_panel.page = Page::Display;
    g_panel.mod.clear();
    g_panel.show_benchmark = true;
}

// The colours of the words for as long as the pause menu draws itself in a theme.
struct Dressed {
    const bool contrast = g_high_contrast;  // changed by the menu itself: its colours stay
    const ImU32 ink = kInk, mute = kMute, soft = kSkInk, line = kLine;
    const ImVec4 track = ImGui::GetStyle().Colors[ImGuiCol_ScrollbarBg], grab = ImGui::GetStyle().Colors[ImGuiCol_ScrollbarGrab];
    explicit Dressed(const PauseLook* look) {
        g_look = look, g_key_theme = look ? look->theme : PageTheme::None;
        g_look_letters = orange_look();
        if (look) kInk = look->ink, kSkInk = look->ink, kMute = look->mute, kLine = look->line;
        if (look) bars(faded(look->field_edge, 0.25f), look->field_edge);
    }
    ~Dressed() {
        g_look = nullptr, g_key_theme = PageTheme::None, g_look_letters = false, g_side_font = 13.5f;
        if (contrast == g_high_contrast) kInk = ink, kMute = mute, kSkInk = soft, kLine = line;
        ImGui::GetStyle().Colors[ImGuiCol_ScrollbarBg] = track, ImGui::GetStyle().Colors[ImGuiCol_ScrollbarGrab] = grab;
    }
    static void bars(ImU32 behind, ImU32 on) {
        ImGui::GetStyle().Colors[ImGuiCol_ScrollbarBg] = ImGui::ColorConvertU32ToFloat4(behind);
        ImGui::GetStyle().Colors[ImGuiCol_ScrollbarGrab] = ImGui::ColorConvertU32ToFloat4(on);
    }
};
// [video] theme, whichever menus the game shows. Inazuma is this menu's own look. High contrast keeps its own colours, and online stays green.
const PauseLook* pause_look(const Config& config, const SettingsOptions& options) {
    if (!options.themes || options.online || g_high_contrast) return nullptr;
    const std::string theme = config.get("video", "theme");
    return same(theme, "arcade") ? &kPauseLooks[0] : same(theme, "victory_light") ? &kPauseLooks[1] : same(theme, "victory_dark") ? &kPauseLooks[2] : nullptr;
}

PauseAction pause_menu(Config& config, const std::string& path, const SettingsOptions& options, const std::vector<StateSlot>& slots,
                       int& slot) {
    g_session.config = &config;
    g_session.path = path;
    g_session.options = options;
    const Dressed dressed(pause_look(config, options));
    apply_test_page();
    if (g_panel.page == Page::Caller && g_panel.caller_page >= options.extra_pages.size()) g_panel.page = Page::States;
    // Online: the savestates and mods pages are not there; the menu opens on the first page left.
    if (g_panel.page == Page::Photo && (options.online || !options.photo_available)) g_panel.page = Page::States;
    if (options.online && (g_panel.page == Page::States || g_panel.page == Page::Mods)) {
        g_panel.page = options.extra_pages.empty() ? Page::Display : Page::Caller;
        g_panel.caller_page = 0;
        g_panel.mod.clear();
    }
    PauseAction action = PauseAction::None;

    // The launcher's layout is about 1240 x 700 CSS pixels: the menu is scaled to fill the
    // window like it, within bounds; the default font follows.
    // The menu sits in a frame over the dimmed game, which stays visible around it.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 full = viewport->Size;
    ImVec2 usable = full, safe_origin = viewport->Pos;
#ifdef __ANDROID__
    SDL_Rect safe{};
    if (SDL_Window *window = SDL_GetRenderWindow(g_renderer); window && SDL_GetWindowSafeArea(window, &safe) && safe.w > 0 && safe.h > 0) {
        usable = ImVec2(float(safe.w),float(safe.h));
        safe_origin = ImVec2(viewport->Pos.x+safe.x,viewport->Pos.y+safe.y);
    }
#endif
    const bool narrow = usable.x / 1240 < 0.8f * usable.y / 700;
    // [accessibility] ui_scale: below 1 the frame shrinks (more of the game around it); above
    // 1 it takes the whole window and its contents grow, as far as the side menu still fits
    // (then with icons only, the narrow window's side menu).
    const float shrink = std::min(1.0f, g_ui_scale), grow = std::max(1.0f, g_ui_scale);
    const float frac_x = g_look ? 1 : grow > 1 ? 0.98f : (narrow ? 0.96f : 0.9f) * shrink;
    const float frac_y = g_look ? 1 : grow > 1 ? 0.97f : (narrow ? 0.94f : 0.88f) * shrink;
    const ImVec2 size(std::floor(usable.x * frac_x), std::floor(usable.y * frac_y));
    const ImVec2 origin(safe_origin.x + std::floor((usable.x - size.x) / 2), safe_origin.y + std::floor((usable.y - size.y) / 2));
    g_u = std::clamp(std::min(size.x / 1240, size.y / 700), 0.5f, 3.0f) * grow * (g_look ? shrink : 1);  // a theme fills the window: only its words get smaller
    // A narrow window (stacked screens), or a menu made too large for its width, gets the side
    // menu as icons only, and so less room.
    bool rail = narrow || size.x / g_u < 1240;
    if (rail) g_u = std::min(std::clamp(std::min(size.x / 760, size.y / 700), 0.5f, 3.0f) * grow, std::max(0.5f, size.x / 760));
    {
        // The left column must fit above Restart and Quit: its height in CSS pixels is about
        // a fixed part (title, Resume, group names, bottom row, footer) plus 44 per page.
        const float column = (rail ? g_look ? 346.0f : 294.0f : 390.0f) + 44.0f * float(nav_entries(options).size());
        g_u = std::min(g_u, std::max(0.5f, size.y / column));
    }
    static const float forced_unit = [] {  // tests: NTR_UI_UNIT fixes the scale (1 = the launcher's pixels)
        const char* env = std::getenv("NTR_UI_UNIT");
        return env ? float(std::atof(env)) : 0.0f;
    }();
    if (forced_unit > 0) g_u = forced_unit;
    ImGuiStyle& style = ImGui::GetStyle();
    style.FontScaleMain = 13 * 1.2f * g_u / (style.FontSizeBase * std::max(0.01f, style.FontScaleDpi));
    style.ScrollbarSize = U(10);
    style.ScrollbarRounding = U(5);

    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(full);
    ImGui::Begin("pause", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    backdrop(dl, origin, size);

    const float side = g_look ? U(rail ? 32 : 40) : rail ? U(18) : U(44), foot_h = U(g_look ? 60 : 44);
    // A theme has its titles in the bar at the top of the window.
    const float bar_h = !g_look ? 0 : U(orange_look() ? 58 : 76), top = g_look ? bar_h + U(orange_look() ? 36 : 22) : U(28);
    const float left_w = rail ? U(62) : U(250), gap = rail ? U(18) : U(30);
    const ImVec2 area_lo(origin.x + side, origin.y + top), area_hi(origin.x + size.x - side, origin.y + size.y - foot_h - (g_look ? U(6) : U(20)));

    const std::vector<NavEntry> entries = nav_entries(options);
    g_side_font = 13.5f;
    for (const float css : {15.5f, 18.0f}) {  // a theme has them larger, all of one size: when the longest fits
        const bool fits = g_look && !rail && (css < 16 || orange_look()) &&
                          std::all_of(entries.begin(), entries.end(), [&](const NavEntry& e) { return text_size(g_fonts.label, css, e.label.c_str()).x <= left_w - U(74); });
        if (fits) g_side_font = css;
    }

    // Up and down stay in the column that has the navigation's focus: ImGui scores rows by
    // height first, so from the page they jumped to the nearest page name on the left (and
    // back). Left and right stay on the same row inside the column (Restart <-> Quit, choice
    // buttons, savestate cards) and cross to the other column when nothing sits beside the
    // focused item on that row. Gamepad B / Circle goes back one level: out of a mod's
    // options to the Mods list, from the page to the active sidebar tab, and from the sidebar
    // back to the game.
    if (ImGui::IsWindowAppearing()) {
        g_panel.focus_page = false;
        g_nav_ring = gamepad_used_last();
    }
    ImGuiContext& g = *GImGui;
    // A list that B closed at the start of this frame still counts: that press does not leave the page too.
    const bool popup_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) || g_open_list.frame == ImGui::GetFrameCount() - 1;
    const float split_x = area_lo.x + left_w + gap / 2;
    bool nav_in_left = true;
    ImRect cur_nav_rect;
    if (g.NavWindow && g.NavId != 0) {
        const ImRect& r = g.NavWindow->NavRectRel[ImGuiNavLayer_Main];
        if (r.Min.x <= r.Max.x && r.Min.y <= r.Max.y) {
            cur_nav_rect = ImGui::WindowRectRelToAbs(g.NavWindow, r);
            nav_in_left = (cur_nav_rect.Min.x + cur_nav_rect.Max.x) / 2 < split_x;
        }
    }

    // Gamepad LB / RB switch pages; B / Circle goes back to the active tab or resumes.
    bool focus_tab_now = false;
    if (!g_pending.active && !popup_open) {
        int current = 0;
        for (size_t i = 0; i < entries.size(); i++) {
            if (is_current(entries[i])) current = int(i);
        }
        const int n = int(entries.size());
        const bool prev = ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false), next = ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false);
        if (prev) go_to(entries[size_t((current + n - 1) % n)]);
        if (next) go_to(entries[size_t((current + 1) % n)]);
        if (prev || next) g_panel.focus_page = true;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            if (!nav_in_left) {
                if (g_panel.page == Page::Mods && shown_mod()) {
                    g_panel.mod.clear();
                    g_panel.focus_page = true;
                } else {
                    focus_tab_now = true;
                }
                if (g.NavMoveScoringItems) ImGui::NavMoveRequestCancel();
            } else {
                action = PauseAction::Resume;
            }
        }
    }

    auto nav_best_result = [&]() -> const ImGuiNavItemData* {
        const ImGuiNavItemData* res = g.NavMoveResultLocal.ID   ? &g.NavMoveResultLocal
                                      : g.NavMoveResultOther.ID ? &g.NavMoveResultOther
                                                                : nullptr;
        if (res != &g.NavMoveResultOther && g.NavMoveResultOther.ID != 0 && g.NavMoveResultOther.Window &&
            g.NavMoveResultOther.Window->ParentWindow == g.NavWindow) {
            if (g.NavMoveResultOther.DistBox < res->DistBox ||
                (g.NavMoveResultOther.DistBox == res->DistBox && g.NavMoveResultOther.DistCenter < res->DistCenter)) {
                res = &g.NavMoveResultOther;
            }
        }
        return res;
    };
    auto same_row = [](const ImGuiNavItemData* res, const ImRect& ref) -> bool {
        if (!res || !res->Window) return false;
        const ImRect rr = ImGui::WindowRectRelToAbs(res->Window, res->RectRel);
        return rr.Min.y < ref.Max.y && rr.Max.y > ref.Min.y;
    };

    bool lock_left = false, lock_page = false;
    bool check_right_enter = false, check_left_exit = false;
    if (g.NavMoveScoringItems && g.NavWindow && !popup_open && !focus_tab_now && !g_panel.focus_page) {
        if (g.NavMoveDir == ImGuiDir_Up || g.NavMoveDir == ImGuiDir_Down) {
            lock_left = !nav_in_left;
            lock_page = nav_in_left;
        } else if (g.NavMoveDir == ImGuiDir_Right && nav_in_left && g.NavId != 0) {
            lock_page = true;
            check_right_enter = true;
        } else if (g.NavMoveDir == ImGuiDir_Left && !nav_in_left && g.NavId != 0) {
            lock_left = true;
            check_left_exit = true;
        }
    }

    // Active sidebar tab geometry, recorded while drawing "nav" so B / Left / empty-page
    // fallback can move focus straight to it on the same frame without being overwritten by
    // the previously focused item in "page".
    struct TabRef {
        ImGuiWindow* window = nullptr;
        ImGuiID id = 0;
        ImGuiID scope = 0;
        ImRect rect_rel;
    } current_tab;
    auto focus_current_tab = [&] {
        if (!current_tab.window || current_tab.id == 0) return;
        ImGui::ClearActiveID();
        ImGui::SetNavWindow(current_tab.window);
        ImGui::SetNavID(current_tab.id, ImGuiNavLayer_Main, current_tab.scope, current_tab.rect_rel);
        ImGui::SetNavCursorVisible(true);
    };

    // --- the left column -------------------------------------------------------------------
    const float nav_edge = g_look ? U(8) : 0;  // the box around the lines goes past the column
    ImGui::SetCursorScreenPos(ImVec2(area_lo.x - nav_edge, area_lo.y));
    // Taller than the column by a few pixels: Restart and Quit end on its bottom, and their
    // outline (centred on the edge) and the navigation cursor go past it, which the child's
    // clipping cut off at some window sizes.
    ImGui::BeginChild("nav", ImVec2(nav_edge + left_w + U(24), area_hi.y - area_lo.y + std::ceil(U(8))), ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_left);
    {
        ImDrawList* nl = ImGui::GetWindowDrawList();
        ImVec2 at = ImGui::GetCursorScreenPos();
        at.x += nav_edge + U(4);
        if (g_look) {
            const char* title = L("Pause");
            const float css = orange_look() ? 28 : 30;
            if (!rail) text_at(dl, g_fonts.heavy, css, ImVec2(orange_look() ? U(30) : U(160), (bar_h - text_size(g_fonts.heavy, css, title).y) / 2), orange_look() ? kDsTitle : IM_COL32_WHITE, title);
            if (!orange_look()) icon(dl, "gear", ImVec2(U(50), bar_h / 2), U(40), IM_COL32_WHITE, kSun, 0);
        } else if (!rail) {
            const char* title = L("Pause");
            const ImVec2 ts = text_size(g_fonts.heavy, 40, title);
            text_at(nl, g_fonts.heavy, 40, ImVec2(at.x - U(2), at.y - U(6)), kInk, title);
            at.y += ts.y - U(8);
            // The game and place, when there is room for them above the rest of the column
            // (Resume, the group names, the pages, then Restart and Quit).
            const float group_h = U(12) + text_size(g_fonts.heavy, 11, "X").y + U(4);
            const float rest = U(18) + U(60) + 3 * group_h + float(entries.size()) * U(44) + U(12) + U(36);
            const float sub_w = std::max(U(40), left_w);
            const ImVec2 ss = options.subtitle.empty() ? ImVec2(0, 0) : text_size(g_fonts.text, 13, options.subtitle.c_str(), sub_w);
            if (ss.y > 0 && at.y + ss.y + rest <= area_hi.y) {
                text_at(nl, g_fonts.text, 13, at, kMute, options.subtitle.c_str(), sub_w);
                at.y += ss.y;
            }
            at.y += U(18);
        }
        ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), at.y));
        if (rail) {
            if (sk("", "play", Tone::On, SkSize::Lg, left_w - U(8), false, "##resume")) action = PauseAction::Resume;
        } else if (act(L("Resume"), left_w - U(8), 52)) {
            action = PauseAction::Resume;
        }
        if (ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
        at.y += U(rail ? 46 : 52) + U(g_look ? 22 : 8);
        if (g_look) {  // the lines' box
            float h = U(6);
            for (size_t i = 0; i < entries.size(); i++) {
                h += U(44);
                if (entries[i].group) h += rail ? i ? U(14) : 0 : U(i ? 8 : 2) + text_size(g_fonts.heavy, 11, entries[i].group).y + U(4);
            }
            look_list(nl, ImVec2(at.x, at.y), ImVec2(at.x + left_w, at.y + h));
            at.y += U(6);
        }
        for (size_t i = 0; i < entries.size(); i++) {
            const char* group = entries[i].group;
            if (group && !rail) {
                at.y += U(!g_look ? 12 : i ? 8 : 2);
                const ImVec2 gs = text_size(g_fonts.heavy, 11, group);
                text_at(nl, g_fonts.heavy, 11, ImVec2(at.x + U(g_look ? 8 : 2), at.y), title_ink(), group);
                at.y += gs.y + U(4);
            } else if (group && (i || !g_look)) {
                at.y += U(14);
            }
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), at.y));
            ImGui::PushID(int(i));
            const NavEntry& e = entries[i];
            if (sk(rail ? "" : e.label.c_str(), e.icon.empty() ? nullptr : e.icon.c_str(), is_current(e) ? Tone::On : Tone::Glass,
                   SkSize::Side, left_w - U(8), !rail, "##page")) {
                go_to(e);
            }
            if (is_current(e)) {
                ImGuiWindow* w = ImGui::GetCurrentWindow();
                current_tab = {w, g.LastItemData.ID, g.CurrentFocusScopeId, ImGui::WindowRectAbsToRel(w, g.LastItemData.NavRect)};
                if (focus_tab_now) {
                    focus_tab_now = false;
                    focus_current_tab();
                }
            }
            if (rail && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", e.label.c_str());
            ImGui::PopID();
            at.y += U(38) + U(6);
        }
        // Restart and Quit, at the bottom.
        const float bottom = area_hi.y;
        const char* restart = L("Restart");
        const char* quit = L("Quit");
        if (options.online) {  // fair play: no Restart online, Quit alone
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), bottom - U(36)));
            if (rail ? sk("×", nullptr, Tone::Red, SkSize::Md, left_w - U(8), false, "##quit")
                     : sk(quit, nullptr, Tone::Red, SkSize::Md, left_w - U(8))) {
                ImGui::OpenPopup("##quit_q");
            }
            if (rail && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", quit);
        } else if (rail) {
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), bottom - U(36) * 2 - U(6)));
            if (sk("", "refresh", Tone::Glass, SkSize::Md, left_w - U(8), false, "##restart")) ImGui::OpenPopup("##restart_q");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", restart);
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), bottom - U(36)));
            if (sk("×", nullptr, Tone::Red, SkSize::Md, left_w - U(8), false, "##quit")) ImGui::OpenPopup("##quit_q");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", quit);
        } else {
            const float half = (left_w - U(8) - U(8)) / 2;
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), bottom - U(36)));
            // The word without its icon when both do not fit (sk() then shrinks it if needed);
            // the icon alone only when even the word cannot fit (large text on a small window).
            const bool with_icon = sk_width(restart, "refresh", SkSize::Md) <= half;
            const bool word = with_icon || sk_width(restart, nullptr, SkSize::Md) * 0.75f <= half;
            if (sk(word ? restart : "", with_icon || !word ? "refresh" : nullptr, Tone::Glass, SkSize::Md, half, false,
                   "##restart")) {
                ImGui::OpenPopup("##restart_q");
            }
            if (!word && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", restart);
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4) + half + U(8), bottom - U(36)));
            if (sk(quit, nullptr, Tone::Red, SkSize::Md, half)) ImGui::OpenPopup("##quit_q");
        }
        ImGui::PopItemFlag();
        const bool refused = options.save_refused && options.save_refused();
        if (!options.online && ask_dialog("##restart_q", restart,
                       refused ? L("Go back to the title screen? Your last save could not be written: it will be lost.")
                               : L("Go back to the title screen? Progress since the last save will be lost."),
                       restart, true)) {
            action = PauseAction::Restart;
        }
        if (ask_dialog("##quit_q", L("Quit the game"),
                       refused ? L("Close the game? Your last save could not be written: it will be lost.")
                               : L("Close the game? Progress since the last save will be lost."),
                       quit, true)) {
            action = PauseAction::Quit;
        }
    }
    ImGui::EndChild();
    if (check_right_enter && g.NavMoveScoringItems && !same_row(nav_best_result(), cur_nav_rect)) {
        ImGui::NavMoveRequestCancel();
        g_panel.focus_page = true;  // taken below, when the page starts (this frame)
        lock_page = false;
    }

    // --- the page: title, tools, then the panel ---------------------------------------------
    ImVec2 page_lo(area_lo.x + left_w + gap, area_lo.y);
    float page_w = area_hi.x - page_lo.x;
    const PageHead head = page_head(options);
    float head_h = 0;
    SettingsOptions::Preview preview;
    if (ImGui::IsWindowAppearing()) g_view.placed = false;
    if (g_panel.page == Page::Display && options.preview) preview = options.preview();
    {
        const float css = !g_look ? 30 : 28;
        const ImVec2 ts = text_size(g_fonts.heavy, css, head.title.c_str());
        // In a theme, in the bar at the top of the window.
        const float head_y = g_look ? (bar_h - ts.y) / 2 : page_lo.y - U(2);
        const float head_x = g_look && !orange_look() ? std::max(page_lo.x, U(150)) : page_lo.x;  // past its stripes
        text_at(dl, g_fonts.heavy, css, ImVec2(head_x, head_y), !g_look ? kInk : IM_COL32_WHITE, head.title.c_str());
        // Tools on the right: "‹ Mods" in a mod's options, "Restore this page" on the settings.
        const bool in_mod = g_panel.page == Page::Mods && shown_mod();
        const bool has_tool = in_mod || !head.sections.empty() || !head.keys.empty();
        const char* tool = in_mod ? L("Back to mods") : L("Restore this page");
        const char* tool_icon = in_mod ? "mods" : "refresh";
        const float tw = has_tool ? sk_width(tool, tool_icon, SkSize::Sm) : 0;
        // Beside it, the language of our menus, on every page.
        std::vector<std::string> tongue_names;
        for (const Language l : languages()) tongue_names.push_back(language_name(l));
        const float tool_y = g_look ? (bar_h - U(30)) / 2 : page_lo.y + U(4);
        const float tongue_w = list_width(tongue_names) + U(kListIcon) + (has_tool ? U(12) : 0);
        const bool languages_on_top = page_lo.x + page_w - tw - tongue_w - U(6) > head_x + ts.x + U(10);
        const float tools_w = tw + (languages_on_top ? tongue_w : 0);
        if (!head.subtitle.empty()) {
            const ImVec2 ss = text_size(g_fonts.label, 13, head.subtitle.c_str());
            const float sx = head_x + ts.x + U(14);
            if (sx + ss.x < page_lo.x + page_w - tools_w - U(20)) {
                text_at(dl, g_fonts.label, 13, ImVec2(sx, g_look ? (bar_h - ss.y) / 2 + U(3) : head_y + ts.y - ss.y - U(6)), g_look ? rgba(214, 230, 255) : kMute, head.subtitle.c_str());
            }
        }
        head_h = g_look ? 0 : ts.y + U(10);
        if (languages_on_top) {
            const float tongue_x = page_lo.x + page_w - tools_w - U(6);
            ImGui::SetCursorScreenPos(ImVec2(tongue_x, tool_y));
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_page);
            choose_language([](const auto& names, int now) { return list_box("language", names, now, "", "globe"); });
            ImGui::PopItemFlag();
        }
        static std::string applied;  // the value set_language last read
        if (get("ui", "language") != applied) {
            applied = get("ui", "language");
            set_language(*g_session.config);
        }
        if (has_tool) {
            ImGui::SetCursorScreenPos(ImVec2(page_lo.x + page_w - tw - U(6), tool_y));
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_page);
            const bool tool_pressed = sk(tool, tool_icon, Tone::Glass, SkSize::Sm, 0, false, "##tool");
            ImGui::PopItemFlag();
            if (tool_pressed) {
                if (in_mod) {
                    g_panel.mod.clear();
                    g_panel.focus_page = true;
                } else {
                    ImGui::OpenPopup("##restore_q");
                }
            }
            if (ask_dialog("##restore_q", L("Restore this page"),
                           L("Put this page's settings back to their defaults?"),
                           L("Restore"), false)) {
                restore_defaults(head.sections, head.keys);
            }
        }
    }
    ImVec2 panel_lo(page_lo.x, page_lo.y + head_h), panel_hi(area_hi.x, area_hi.y);
    // The Display page beside its preview, or under it on a narrow window.
    if (preview.available) {
        {
            const SettingsOptions::Preview& p = preview;
            ImVec2 view_lo = panel_lo, view_hi = panel_hi;
            if (rail) {
                view_hi.y = panel_lo.y + std::floor((panel_hi.y - panel_lo.y) * 0.45f);
                panel_lo.y = view_hi.y + U(g_look ? 18 : 10);
            } else {
                view_lo.x = panel_hi.x - std::floor((panel_hi.x - panel_lo.x) * 0.46f);
                panel_hi.x = view_lo.x - U(g_look ? 18 : 12);
            }
            preview_panel(dl, view_lo, view_hi, p, !popup_open && !g_pending.active, rail);
        }
    }
    panel_back(dl, panel_lo, panel_hi);
    const float inside = g_look ? U(6) : 0;  // clear of a theme's edges
    ImGui::SetCursorScreenPos(ImVec2(panel_lo.x, panel_lo.y + std::max(inside, U(3))));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(24), U(g_look ? 12 : 16)));
    ImGui::BeginChild("page", ImVec2(panel_hi.x - panel_lo.x - inside, panel_hi.y - panel_lo.y - std::max(2 * inside, U(3))),
                      ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    const bool focusing_page = g_panel.focus_page;
    if (g_panel.focus_page) {  // right from the sidebar, or LB / RB: the first item of the page
        g_panel.focus_page = false;
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNavCursorVisible(true);  // the focus API leaves the yellow cursor hidden otherwise
    }
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_page);
    switch (g_panel.page) {
        case Page::States: states_page(slots, options.state_mods, action, slot); break;
        case Page::Photo: photo_page(options, action); break;
        case Page::Caller:
            if (options.extra_pages[g_panel.caller_page].icon == "trophy") {
                toggle_row(L("Achievement notifications"), L("A notice in the corner of the screen when you unlock an achievement."), "ui", "achievement_popups");
                ImGui::Dummy(ImVec2(1, U(8)));
            }
            options.extra_pages[g_panel.caller_page].draw();
            break;
        case Page::Display: display_page(action); break;
        case Page::Sound: sound_page(); break;
        case Page::Controls: controls_page(); break;
        case Page::Game: game_page(); break;
        case Page::Accessibility: accessibility_page(); break;
        case Page::Mods: mods_page(); break;
    }
    ImGui::PopItemFlag();
    ImGui::Dummy(ImVec2(1, U(16)));
    // The arrows bring the chosen item just inside the page: its description stayed under the edge,
    // and Down from the last row of the DS drawing went to the other column, the next row being
    // out of sight. A row's height more is shown on each side.
    if (ImGuiWindow* page = ImGui::GetCurrentWindow(); g.NavJustMovedToId != 0 && g.NavWindow == page) {
        ImRect rect = ImGui::WindowRectRelToAbs(page, page->NavRectRel[ImGuiNavLayer_Main]);
        rect.Min.y -= U(44);
        rect.Max.y += U(44);
        ImGui::ScrollToRect(page, rect, ImGuiScrollFlags_KeepVisibleEdgeY | ImGuiScrollFlags_NoScrollParent);
    }
    // For tests: NTR_UI_SCROLL=<percent> keeps the page scrolled that far down.
    if (const char* scroll = std::getenv("NTR_UI_SCROLL")) ImGui::SetScrollY(ImGui::GetScrollMaxY() * float(std::atoi(scroll)) / 100);
    ImGui::EndChild();

    // If entering an empty page (e.g. Achievements or Mods with no options), or pressing Left
    // with no same-row item to the left inside the page, move focus straight to the active tab.
    if (focusing_page && g.NavMoveScoringItems) {
        ImGui::NavMoveRequestCancel();
        focus_current_tab();
    } else if (check_left_exit && g.NavMoveScoringItems && !same_row(nav_best_result(), cur_nav_rect)) {
        ImGui::NavMoveRequestCancel();
        focus_current_tab();
    }

    footer(dl, ImVec2(origin.x, origin.y + size.y - foot_h), ImVec2(origin.x + size.x, origin.y + size.y - (g_look ? U(10) : 0)), side);

    // The PC did not keep up with the 3D resolution (the host's slowdown notice): asked once,
    // when the menu opens. Yes stores the lower one like the Display page's choice (the settings
    // file, then the host applies it); No, Escape or B keeps it. Either way, not asked again.
    const SettingsOptions::Lower3d& lower = options.lower_3d;
    static bool lower_asked = false;
    if (ImGui::IsWindowAppearing()) lower_asked = false;
    if (lower.to > 0 && !lower_asked && !popup_open) {
        lower_asked = true;
        ImGui::OpenPopup("##lower_3d");
    }
    if (lower.to > 0) {
        char question[400], yes[64], no[64];
        std::snprintf(question, sizeof question,
                      L("Your PC could not keep up with the 3D at ×%d: frames came late and the sound cut out. Switch the 3D resolution to ×%d? You can change it at any time on the Display page."),
                      lower.from, lower.to);
        std::snprintf(yes, sizeof yes, L("Switch to ×%d"), lower.to);
        std::snprintf(no, sizeof no, L("Keep ×%d"), lower.from);
        bool kept = false;
        if (ask_dialog("##lower_3d", L("3D resolution too high"), question, yes, false, no, &kept)) {
            store("video", "resolution_3d", std::to_string(lower.to));
            if (lower.answer) lower.answer(true);
        } else if (kept && lower.answer) {
            lower.answer(false);
        }
    }

    ImGui::End();
    return action;
}

// ===========================================================================================
// Achievements
// ===========================================================================================

// --- speedrun timer and match statistics -----------------------------------------------------

namespace {

// LiveSplit's colours for a split (ntr/speedrun.h SplitColour), on the menu's dark glass.
ImU32 split_ink(SplitColour c) {
    if (g_look && g_look->theme == PageTheme::VictoryLight) {  // on white: darker
        switch (c) {
            case SplitColour::Gold: return rgba(176, 122, 0);
            case SplitColour::AheadGaining:
            case SplitColour::AheadLosing: return rgba(18, 136, 62);
            case SplitColour::BehindGaining:
            case SplitColour::BehindLosing: return rgba(200, 40, 40);
            case SplitColour::None: return kInk;
        }
    }
    switch (c) {
        case SplitColour::Gold: return kYellow;
        case SplitColour::AheadGaining: return rgba(41, 214, 96);
        case SplitColour::AheadLosing: return rgba(122, 214, 150);
        case SplitColour::BehindGaining: return rgba(230, 120, 120);
        case SplitColour::BehindLosing: return rgba(255, 70, 70);
        case SplitColour::None: break;
    }
    return kSkInk;
}

// The time of the run: green ahead of the personal best, red behind, white without one.
ImU32 live_ink(const SpeedrunTimer& t) {
    int64_t d = 0;
    if (!t.running()) return kMute;
    if (!t.live_delta(d)) return g_look ? kInk : IM_COL32_WHITE;
    return d < 0 ? rgba(41, 214, 96) : rgba(255, 90, 90);
}

constexpr ImU32 kAssistInk = rgba(255, 160, 70);

// What made a run assisted (the reasons speedrun_game.cpp records), translated.
const char* assist_reason_text(const std::string& reason) {
    if (reason == "rewind") return L("rewind");
    if (reason == "fast_forward") return L("fast forward");
    if (reason == "save_state") return L("savestates");
    if (reason == "debug") return L("memory cheats");  // NTR_POKE (host.cpp apply_pokes)
    return reason.c_str();
}
constexpr ImU32 kHomeInk = rgba(58, 160, 255);  // the player's team: the launcher's blue
constexpr ImU32 kAwayInk = rgba(255, 96, 86);   // the rival: red, as on the game's score box

// The foot of what this frame's overlay has put in the top left corner: fps_counter goes under it.
float g_corner_foot = 0;
int g_corner_frame = -1;
int g_page_timer_frame = -1;  // the last with the speedrun's time over a page
void corner_taken(bool left, float foot) {
    if (!left) return;
    const int frame = ImGui::GetFrameCount();
    g_corner_foot = g_corner_frame == frame ? std::max(g_corner_foot, foot) : foot;
    g_corner_frame = frame;
}

}  // namespace

void speedrun_overlay(const SpeedrunTimer& timer, int corner, bool page) {
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    if (page) {  // its corners have its title and its keys: the time alone at the top, fps_counter beside it
        g_u = overlay_unit(io);
        const std::string time = speedrun_format(timer.frames());
        const ImVec2 t = text_size(g_fonts.heavy, 12, time.c_str());
        const ImVec2 hi(io.DisplaySize.x / 2 - U(2), t.y + U(2)), lo(hi.x - t.x - U(12), 0);
        dl->AddRectFilled(lo, hi, rgba(6, 14, 40, 0.72f), U(3));
        text_at(dl, g_fonts.heavy, 12, ImVec2(lo.x + U(6), U(1)), live_ink(timer), time.c_str());
        g_page_timer_frame = ImGui::GetFrameCount();
        g_u = saved_u;
        return;
    }
    g_u = std::clamp(io.DisplaySize.y / 620, 0.55f, 2.4f);  // a little smaller than the notices
    const float pad = U(8);
    const std::string time = speedrun_format(timer.frames());
    // Second line: the last split and its delta, or the personal best's next split.
    std::string line;
    std::string delta_text;
    ImU32 delta_ink = kSkInk;
    const auto& run = timer.splits();
    if (!run.empty()) {
        line = run.back().name;
        int64_t d = 0;
        if (timer.delta(run.size() - 1, d)) {
            delta_text = speedrun_format(d, true);
            delta_ink = split_ink(timer.colour(run.size() - 1));
        } else {
            delta_text = speedrun_format(run.back().frames);
        }
    } else if (!timer.next_split_name().empty()) {
        line = std::string(L("Next:")) + " " + timer.next_split_name();
    }
    const char* tag = timer.assisted() ? L("ASSISTED") : (!timer.running() ? L("STOPPED") : nullptr);
    const ImVec2 ts = text_size(g_fonts.heavy, 22, time.c_str());
    const ImVec2 ls = line.empty() ? ImVec2(0, 0) : text_size(g_fonts.label, 11.5f, line.c_str());
    const ImVec2 ds = delta_text.empty() ? ImVec2(0, 0) : text_size(g_fonts.heavy, 11.5f, delta_text.c_str());
    const ImVec2 gs = tag ? text_size(g_fonts.heavy, 9.5f, tag) : ImVec2(0, 0);
    const float width = std::max({ts.x + (tag ? gs.x + U(8) : 0), ls.x + (ds.x ? ds.x + U(10) : 0), U(120)}) + pad * 2;
    const float height = ts.y + (line.empty() ? 0 : std::max(ls.y, ds.y)) + pad * 1.5f;
    const float margin = U(10);
    const float x = (corner & 1) ? io.DisplaySize.x - width - margin : margin;
    const float y = (corner & 2) ? io.DisplaySize.y - height - margin : margin;
    const ImVec2 lo(x, y), hi(x + width, y + height);
    corner_taken(corner == 0, hi.y);
    dl->AddRectFilledMultiColor(lo, hi, rgba(10, 24, 62, 0.78f), rgba(10, 24, 62, 0.78f), rgba(6, 14, 40, 0.84f),
                                rgba(6, 14, 40, 0.84f));
    dl->AddRect(lo, hi, rgba(120, 190, 255, 0.22f));
    const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.5f, lo.y), ImVec2(lo.x + width * 0.5f - U(4), lo.y + U(2)),
                             ImVec2(lo.x, lo.y + U(2))};
    dl->AddConvexPolyFilled(strip, 4, timer.assisted() ? kAssistInk : kCyan);
    text_at(dl, g_fonts.heavy, 22, ImVec2(lo.x + pad, lo.y + pad * 0.6f), live_ink(timer), time.c_str());
    if (tag) {
        text_at(dl, g_fonts.heavy, 9.5f, ImVec2(hi.x - pad - gs.x, lo.y + pad * 0.6f + (ts.y - gs.y) / 2),
                timer.assisted() ? kAssistInk : kMute, tag);
    }
    if (!line.empty()) {
        const float ly = lo.y + pad * 0.6f + ts.y;
        dl->PushClipRect(lo, ImVec2(hi.x - pad - (ds.x ? ds.x + U(6) : 0), hi.y), true);
        text_at(dl, g_fonts.label, 11.5f, ImVec2(lo.x + pad, ly), kSkInk, line.c_str());
        dl->PopClipRect();
        if (ds.x) text_at(dl, g_fonts.heavy, 11.5f, ImVec2(hi.x - pad - ds.x, ly), delta_ink, delta_text.c_str());
    }
    g_u = saved_u;
}

bool speedrun_page(const SpeedrunTimer& timer, const std::string& splits_file, const std::string& reset_hint) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float width = ImGui::GetContentRegionAvail().x;
    bool new_run = false;
    {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const std::string time = speedrun_format(timer.frames());
        const ImVec2 ts = text_size(g_fonts.heavy, 30, time.c_str());
        text_at(dl, g_fonts.heavy, 30, at, live_ink(timer), time.c_str());
        char sub[160];
        std::snprintf(sub, sizeof sub, L("Attempts: %d"), timer.attempts());
        const char* state = timer.assisted() ? L("Assisted run: it will not be recorded")
                            : timer.running() ? L("Run in progress")
                                              : L("No run in progress");
        text_at(dl, g_fonts.label, 13, ImVec2(at.x + ts.x + U(16), at.y + U(4)), timer.assisted() ? kAssistInk : kSkInk,
                state);
        text_at(dl, g_fonts.label, 12, ImVec2(at.x + ts.x + U(16), at.y + U(22)), kMute, sub);
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y + U(8)));
        ImGui::Dummy(ImVec2(width, 0));
    }
    if (sk(L("New run"), "refresh", Tone::Glass, SkSize::Sm)) new_run = true;
    ImGui::Dummy(ImVec2(0, U(6)));

    section(L("SPLITS"));
    const auto& run = timer.splits();
    const auto& pb = timer.personal_best();
    const size_t rows = std::max(run.size(), pb.size());
    if (rows == 0) note(L("No split yet: they come by themselves, at each chapter and each match won."));
    for (size_t i = 0; i < rows; ++i) {
        const bool done = i < run.size();
        const SpeedrunSplit& s = done ? run[i] : pb[i];
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = U(26);
        const std::string time = speedrun_format(s.frames);
        std::string delta;
        ImU32 ink = kSkInk;
        int64_t d = 0;
        if (done && timer.delta(i, d)) {
            delta = speedrun_format(d, true);
            ink = split_ink(timer.colour(i));
        } else if (done && timer.colour(i) == SplitColour::Gold) {
            ink = title_ink();
        }
        const ImU32 name_ink = done ? kInk : faded(kMute, 0.8f);
        const ImVec2 tsz = text_size(g_fonts.label, 13, time.c_str());
        const float time_x = p.x + width - tsz.x;
        const float delta_x = time_x - U(90);
        dl->PushClipRect(p, ImVec2(delta_x - U(8), p.y + h), true);
        text_at(dl, g_fonts.label, 13, ImVec2(p.x, p.y + U(4)), name_ink, s.name.c_str());
        dl->PopClipRect();
        if (!delta.empty()) text_at(dl, g_fonts.heavy, 12.5f, ImVec2(delta_x, p.y + U(4)), ink, delta.c_str());
        text_at(dl, g_fonts.label, 13, ImVec2(time_x, p.y + U(4)), done ? g_look ? kInk : IM_COL32_WHITE : kMute, time.c_str());
        dl->AddLine(ImVec2(p.x, p.y + h - 0.5f), ImVec2(p.x + width, p.y + h - 0.5f), kLine, 1);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
        ImGui::Dummy(ImVec2(width, 0));
    }
    if (timer.assisted()) {
        std::string why = L("Used during this run:");
        const char* sep = " ";
        for (const std::string& r : timer.assist_reasons()) {
            why += sep;
            why += assist_reason_text(r);
            sep = ", ";
        }
        tip(why.c_str());
    }
    section(L("RULES"));
    note(L("In-game time: the game's own frames, loadings included; the pause menu is not counted. The run starts when you leave the title screen."));
    note(L("Rewind, fast forward, savestates and memory cheats mark the run as assisted: it is shown in orange and never becomes your personal best."));
    if (!reset_hint.empty()) note(reset_hint.c_str());
    if (!splits_file.empty()) note((std::string(L("Splits file (LiveSplit .lss next to it):")) + " " + splits_file).c_str());
    return new_run;
}

namespace {

// One line of the statistics: the label in the middle, a value on each side and a bar that
// splits between the two teams.
void stat_row(ImDrawList* dl, ImVec2 p, float width, float scale, const char* label, int home, int away,
              const char* suffix = "") {
    char a[24], b[24];
    if (home < 0) std::snprintf(a, sizeof a, "—");
    else std::snprintf(a, sizeof a, "%d%s", home, suffix);
    if (away < 0) std::snprintf(b, sizeof b, "—");
    else std::snprintf(b, sizeof b, "%d%s", away, suffix);
    const float font = 14 * scale;
    const ImVec2 as = text_size(g_fonts.heavy, font, a), bs = text_size(g_fonts.heavy, font, b);
    const ImVec2 ls = text_size(g_fonts.label, 12.5f * scale, label);
    text_at(dl, g_fonts.heavy, font, p, home > away ? g_look ? kInk : IM_COL32_WHITE : g_look ? kMute : kSkInk, a);
    text_at(dl, g_fonts.heavy, font, ImVec2(p.x + width - bs.x, p.y), away > home ? g_look ? kInk : IM_COL32_WHITE : g_look ? kMute : kSkInk, b);
    text_at(dl, g_fonts.label, 12.5f * scale, ImVec2(p.x + (width - ls.x) / 2, p.y + (as.y - ls.y) / 2), kMute, label);
    const float by = p.y + as.y + U(2) * scale, bh = U(4) * scale;
    const int total = home >= 0 && away >= 0 ? home + away : 0;
    const float part = total > 0 ? float(home) / float(total) : 0.5f;
    const float mid = p.x + width * part;
    dl->AddRectFilled(ImVec2(p.x, by), ImVec2(mid - U(1), by + bh), faded(kHomeInk, total ? 0.9f : 0.25f));
    dl->AddRectFilled(ImVec2(mid + U(1), by), ImVec2(p.x + width, by + bh), faded(kAwayInk, total ? 0.9f : 0.25f));
}

// The statistics' lines, from `p` over `width`; returns the height used.
float stats_rows(ImDrawList* dl, ImVec2 p, float width, float scale, const MatchStatsView& v) {
    const MatchStatsTracker& s = *v.stats;
    const TeamMatchStats &h = s.team(0), &a = s.team(1);
    const float step = U(34) * scale;
    float y = p.y;
    stat_row(dl, ImVec2(p.x, y), width, scale, L("Goals"), h.goals, a.goals);
    y += step;
    if (!v.detailed) return y - p.y;
    stat_row(dl, ImVec2(p.x, y), width, scale, L("Possession"), s.possession_percent(0), s.possession_percent(1), "%");
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, L("Shots"), h.shots, a.shots);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, L("Saves"), h.saves, a.saves);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, L("Passes"), h.passes, a.passes);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, L("Balls won"), h.balls_won, a.balls_won);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, L("Techniques"), h.techniques, a.techniques);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, L("TP spent"), h.tp_spent, a.tp_spent);
    y += step;
    return y - p.y;
}

void team_heads(ImDrawList* dl, ImVec2 p, float width, float scale, const MatchStatsView& v) {
    const char* home = v.home.empty() ? L("Your team") : v.home.c_str();
    const char* away = v.away.empty() ? L("Rival") : v.away.c_str();
    const ImVec2 as = text_size(g_fonts.heavy, 15 * scale, away);
    dl->PushClipRect(p, ImVec2(p.x + width / 2 - U(6), p.y + U(40)), true);
    text_at(dl, g_fonts.heavy, 15 * scale, p, kHomeInk, home);
    dl->PopClipRect();
    dl->PushClipRect(ImVec2(p.x + width / 2 + U(6), p.y), ImVec2(p.x + width, p.y + U(40)), true);
    text_at(dl, g_fonts.heavy, 15 * scale, ImVec2(p.x + width - as.x, p.y), kAwayInk, away);
    dl->PopClipRect();
}

}  // namespace

void match_stats_page(const MatchStatsView& v) {
    if (!v.stats) {
        note(L("No match played since the game started. The statistics of the match in progress, or of the last one, are shown here."));
        return;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float width = std::min(ImGui::GetContentRegionAvail().x, U(560));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    text_at(dl, g_fonts.heavy, 12.5f, p, title_ink(), v.live ? L("MATCH IN PROGRESS") : L("LAST MATCH"));
    team_heads(dl, ImVec2(p.x, p.y + U(22)), width, 1, v);
    const float used = stats_rows(dl, ImVec2(p.x, p.y + U(52)), width, 1, v);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + U(56) + used));
    ImGui::Dummy(ImVec2(width, 0));
    if (!v.detailed) note(L("Only the goals are known on this cartridge for now: its match memory is not mapped yet."));
    else note(L("Measured from the game's memory while you play: possession counts the time each team holds the ball, a shot is a kick that reaches the rival's goal area, a technique is a player spending TP."));
    if (!v.detailed || !v.training_solo || g_session.options.online || !g_session.options.trials) return;
    section(L("TRAINING TARGETS"));
    if (v.training_interrupted) { note(L("Timeline changed. Targets restart in the next match.")); return; }
    const MatchTrainingProgress training = v.stats->training();
    if (!training.measured) { note(L("Waiting for match data.")); return; }
    note(L("Optional practice. Measured from the first observed frame; no rewards or changes to your save."));
    auto progress = [&](const char* label, int now, int target, bool reached) {
        const std::string text = std::string(label) + "  " + std::to_string(now) + " / " + std::to_string(target);
        if (reached) tip((text + "  ·  " + L("Target reached")).c_str());
        else note(text.c_str());
    };
    progress(L("Score two goals"), training.goals, MatchTrainingProgress::kGoals, training.goals_reached());
    progress(L("Use three techniques"), training.techniques, MatchTrainingProgress::kTechniques, training.techniques_reached());
    const std::string economy = std::string(L("Score a goal within 40 TP")) + "  " + std::to_string(training.goals) +
        " / 1  ·  " + std::to_string(training.tp_spent) + " / " + std::to_string(MatchTrainingProgress::kBudget);
    if (training.budget_reached()) tip((economy + "  ·  " + L("Target reached")).c_str());
    else if (training.tp_spent > MatchTrainingProgress::kBudget) note((economy + "  ·  " + L("Budget exceeded")).c_str());
    else note(economy.c_str());
}

void match_stats_card(const MatchStatsView& v, float shown) {
    if (!v.stats) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = std::clamp(io.DisplaySize.y / 620, 0.55f, 2.4f);
    // Compact: the game's own screens go on under it for the 12 seconds it stays.
    constexpr float kScale = 0.72f;
    const float pad = U(10), width = std::min(U(300), io.DisplaySize.x - U(24));
    const float rows = v.detailed ? 8 : 1;
    const float height = pad * 2 + U(14) + U(20) + rows * U(34) * kScale;
    const float top = U(12);
    const ImVec2 lo((io.DisplaySize.x - width) / 2, top - (1 - shown) * (top + height));
    const ImVec2 hi(lo.x + width, lo.y + height);
    dl->AddRectFilledMultiColor(lo, hi, faded(rgba(10, 24, 62), 0.95f * shown), faded(rgba(10, 24, 62), 0.95f * shown),
                                faded(rgba(6, 14, 40), 0.97f * shown), faded(rgba(6, 14, 40), 0.97f * shown));
    dl->AddRect(lo, hi, faded(rgba(120, 190, 255, 0.28f), shown));
    const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.62f, lo.y), ImVec2(lo.x + width * 0.62f - U(6), lo.y + U(3)),
                             ImVec2(lo.x, lo.y + U(3))};
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(strip, 4, faded(kCyan, shown));
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, strip[1], faded(kCyan, shown),
                                                  faded(kBlue, shown));
    const ImVec2 in(lo.x + pad, lo.y + pad);
    text_at(dl, g_fonts.heavy, 10, in, kYellow, L("MATCH STATISTICS"));
    team_heads(dl, ImVec2(in.x, in.y + U(14)), width - pad * 2, kScale, v);
    stats_rows(dl, ImVec2(in.x, in.y + U(34)), width - pad * 2, kScale, v);
    g_u = saved_u;
}

void achievements_list(const Achievements& achievements, SDL_Renderer* renderer) {
    const auto& all = achievements.list();
    if (all.empty()) {
        note(L("No achievements found (achievements/achievements.json next to the game)."));
        return;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int unlocked = achievements.unlocked_count(), total = int(all.size());
    {
        char count[32], of[64];
        std::snprintf(count, sizeof count, "%d", unlocked);
        std::snprintf(of, sizeof of, L("/ %d unlocked"), total);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const ImVec2 cs = text_size(g_fonts.heavy, 26, count), os = text_size(g_fonts.label, 13, of);
        text_at(dl, g_fonts.heavy, 26, at, title_ink(), count);
        text_at(dl, g_fonts.label, 13, ImVec2(at.x + cs.x + U(8), at.y + cs.y - os.y - U(5)), kMute, of);
        const float bar_x = at.x + cs.x + U(8) + os.x + U(18);
        bar(dl, ImVec2(bar_x, at.y + cs.y / 2 - U(4)), width - (bar_x - at.x), U(8), float(unlocked) / float(total));
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + cs.y + U(8)));
        ImGui::Dummy(ImVec2(width, 0));
    }

    // The unlocked ones first, the most recent on top; the locked ones after, in file order.
    std::vector<const Achievement*> sorted;
    sorted.reserve(all.size());
    for (const Achievement& a : all) sorted.push_back(&a);
    std::stable_sort(sorted.begin(), sorted.end(), [&](const Achievement* a, const Achievement* b) {
        const AchievementStatus& sa = achievements.status(a->id);
        const AchievementStatus& sb = achievements.status(b->id);
        if (sa.unlocked != sb.unlocked) return sa.unlocked;
        return sa.unlocked && sa.unlocked_at > sb.unlocked_at;
    });

    const float size = U(46);
    for (const Achievement* a : sorted) {
        const AchievementStatus& status = achievements.status(a->id);
        const bool secret = a->hidden && !status.unlocked;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x, pad = U(8);
        const std::string when = status.unlocked ? short_date(status.unlocked_at) : "";
        const float when_w = when.empty() ? 0 : text_size(g_fonts.label, 12, when.c_str()).x + U(16);
        const float text_x = p.x + size + U(14);
        const float text_w = std::max(U(40), width - (text_x - p.x) - when_w);
        const char* name = secret ? L("Secret achievement") : a->name().c_str();
        const char* desc = secret ? L("Keep playing to find out.") : a->description().c_str();
        const ImVec2 ns = text_size(g_fonts.label, 14.5f, name, text_w);
        const ImVec2 ds = text_size(g_fonts.text, 12, desc, text_w);
        const float height = std::max(size, ns.y + ds.y) + pad * 2;
        SDL_Texture* texture = secret ? nullptr : png_texture(renderer, achievements.icon_path(*a));
        achievement_icon(dl, texture, ImVec2(p.x, p.y + (height - size) / 2), size, status.unlocked);
        const float ty = p.y + (height - ns.y - ds.y) / 2;
        const float fade = status.unlocked ? 1 : 0.6f;
        text_at(dl, g_fonts.label, 14.5f, ImVec2(text_x, ty), faded(kInk, fade), name, text_w);
        text_at(dl, g_fonts.text, 12, ImVec2(text_x, ty + ns.y), faded(kMute, fade), desc, text_w);
        if (!when.empty()) {
            const ImVec2 ws = text_size(g_fonts.label, 12, when.c_str());
            text_at(dl, g_fonts.label, 12, ImVec2(p.x + width - ws.x, p.y + (height - ws.y) / 2), g_look ? kMute : kYellow, when.c_str());
        }
        dl->AddLine(ImVec2(p.x, p.y + height - 0.5f), ImVec2(p.x + width, p.y + height - 0.5f), kLine, 1);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + height));
        ImGui::Dummy(ImVec2(width, 0));
    }
}

void achievement_popup(const std::string& name, int others, SDL_Renderer* renderer, const std::string& icon_path, float shown) {
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const float pad = U(12), icon_size = U(44);
    const char* title = others ? L("ACHIEVEMENTS UNLOCKED") : L("ACHIEVEMENT UNLOCKED");
    char all[160];
    std::snprintf(all, sizeof all, L("%d achievements, listed in the pause menu"), others + 1);
    const std::string text = others ? all : name;
    const float text_width = std::max(text_size(g_fonts.heavy, 11, title).x, text_size(g_fonts.label, 15, text.c_str()).x);
    const float width = std::min(icon_size + text_width + pad * 3, io.DisplaySize.x - pad * 2), height = icon_size + pad * 2;
    // It slides down from above the top right corner as `shown` goes to 1.
    const ImVec2 lo(io.DisplaySize.x - width - pad, pad - (1 - shown) * (height + pad));
    const ImVec2 hi(lo.x + width, lo.y + height);
    dl->AddRectFilledMultiColor(lo, hi, faded(rgba(10, 24, 62), 0.95f * shown), faded(rgba(10, 24, 62), 0.95f * shown),
                                faded(rgba(6, 14, 40), 0.97f * shown), faded(rgba(6, 14, 40), 0.97f * shown));
    dl->AddRect(lo, hi, faded(rgba(120, 190, 255, 0.28f), shown));
    const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.62f, lo.y), ImVec2(lo.x + width * 0.62f - U(6), lo.y + U(3)),
                             ImVec2(lo.x, lo.y + U(3))};
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(strip, 4, faded(kCyan, shown));
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, strip[1], faded(kCyan, shown), faded(kBlue, shown));
    achievement_icon(dl, png_texture(renderer, icon_path), ImVec2(lo.x + pad, lo.y + pad), icon_size, true, shown);
    const float text_x = lo.x + pad * 2 + icon_size;
    const ImVec2 t1 = text_size(g_fonts.heavy, 11, title), t2 = text_size(g_fonts.label, 15, text.c_str());
    const float text_y = lo.y + (height - t1.y - t2.y) / 2;
    dl->PushClipRect(lo, ImVec2(hi.x - pad, hi.y), true);
    text_at(dl, g_fonts.heavy, 11, ImVec2(text_x, text_y), faded(kYellow, shown), title);
    text_at(dl, g_fonts.label, 15, ImVec2(text_x, text_y + t1.y), faded(IM_COL32_WHITE, shown), text.c_str());
    dl->PopClipRect();
    g_u = saved_u;
}

// The PC does not keep up with the 3D resolution: a notice in the top right corner of an
// overlay frame, drawn like the achievement's (a yellow strip for a warning), that sends the
// player to the pause menu. `shown` runs from 0 (hidden) to 1; `below_popup` puts it under
// the achievement's notice when both are on screen.
// Playing with the buttons (button_play.h): what the DS buttons do on the screen shown now, each with
// the key or the gamepad button bound to it in Controls, as the device used last shows it. Drawn in
// the area the host gives (the renderer's logical pixels: a part of the picture without the game's
// own buttons and texts), in a row when it fits, else one under the other, smaller if need be.
void button_hints(Config& config, const std::vector<std::pair<std::string, std::string>>& hints, float ax, float ay,
                  float aw, float ah) {
    if (hints.empty()) return;
    if (!g_session.config) g_session.config = &config;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    ax *= g_overlay_scale, ay *= g_overlay_scale, aw *= g_overlay_scale, ah *= g_overlay_scale;
    const bool gamepad = gamepad_used_last();
    const Family family = family_of(connected_pad());
    struct Item {
        InputView view;
        const char* text;
        float width;
    };
    std::vector<Item> items;
    auto measure = [&](float& row_w, float& col_w) {
        row_w = col_w = 0;
        for (Item& it : items) {
            it.width = view_width(it.view) + U(6) + text_size(g_fonts.label, 13, it.text).x;
            row_w += it.width + U(18);
            col_w = std::max(col_w, it.width);
        }
        row_w -= U(18);
    };
    for (const auto& [button, text] : hints) {
        const std::vector<std::string> bound = list_items(get(binding_section(gamepad), button.c_str()));
        if (!bound.empty()) items.push_back({input_view(bound.front(), gamepad, family), L(text.c_str()), 0});
    }
    const float base = std::min(overlay_unit(io), 1.6f * g_ui_scale);
    // Smaller when the area has no room for it, then without the last hints.
    for (float k = 1; !items.empty(); k -= 0.1f) {
        if (k < 0.5f) {
            items.pop_back();
            if (items.empty()) break;
            k = 1;
        }
        g_u = base * k;
        float row_w, col_w;
        measure(row_w, col_w);
        const float pad = U(8), h = U(28), n = float(items.size());
        const bool row = row_w + 2 * pad <= aw && h + 2 * pad <= ah;
        const float lean = row ? 0 : kSkew * (n - 1) * h / 2;  // the panel's slant between its first and last lines
        const bool column = !row && col_w + 2 * (pad + lean) <= aw && n * h + 2 * pad <= ah;
        if (!row && !column) continue;
        const float bw = (row ? row_w : col_w) + 2 * (pad + lean), bh = (row ? h : n * h) + 2 * pad;
        // at the bottom of the area, in its middle
        const ImVec2 lo(std::floor(ax + (aw - bw) / 2), std::floor(ay + ah - bh - std::min(U(8), (ah - bh) / 2)));
        const ImVec2 hi(lo.x + bw, lo.y + bh);
        fill(dl, lo, hi, kSkew, rgba(6, 16, 44, 0.78f), rgba(6, 16, 44, 0.78f), -1, U(3));
        outline(dl, lo, hi, kSkew, rgba(120, 190, 255, 0.28f), U(1), -1, U(3));
        float x = lo.x + pad + lean, cy = lo.y + pad + h / 2;
        for (const Item& it : items) {
            draw_view(dl, x, cy, it.view, family, kSkInk);
            const ImVec2 ts = text_size(g_fonts.label, 13, it.text);
            text_at(dl, g_fonts.label, 13, ImVec2(x + view_width(it.view) + U(6), cy - ts.y / 2), IM_COL32_WHITE, it.text);
            if (row) x += it.width + U(18);
            else cy += h;
        }
        break;
    }
    g_u = saved_u;
}

// The player the buttons move in a match: a yellow arrow over his head (the renderer's logical pixels
// of his feet, and of one DS pixel). `target`: the teammate a pass goes to, a smaller white one.
void player_marker(float x, float y, float scale, bool target) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    x *= g_overlay_scale;  // the overlay draws in output pixels (begin_overlay_frame)
    y *= g_overlay_scale;
    scale *= g_overlay_scale;
    const float s = target ? std::max(3.0f, 4 * scale) : std::max(4.0f, 5 * scale), top = y - 26 * scale;
    dl->AddTriangleFilled(ImVec2(x - s, top - s * 1.6f), ImVec2(x + s, top - s * 1.6f), ImVec2(x, top), target ? IM_COL32_WHITE : kYellow);
    dl->AddTriangle(ImVec2(x - s, top - s * 1.6f), ImVec2(x + s, top - s * 1.6f), ImVec2(x, top), rgba(6, 14, 40), 1.5f);
}

void distinct_player_marker(float x, float y, float scale, bool target, const SDL_FRect& clip) {
    const float k=g_overlay_scale;
    const auto mesh=match_markers::geometry({clip.x*k,clip.y*k,clip.w*k,clip.h*k},
        x*k,(y-26*scale)*k,scale*k,target?match_markers::Role::PassTarget:match_markers::Role::Mover);
    ImDrawList* dl=ImGui::GetForegroundDrawList();
    for (int i=0;i<mesh.count;++i) {
        const auto &t=mesh.triangles[i];
        dl->AddTriangleFilled({t.p[0].x,t.p[0].y},{t.p[1].x,t.p[1].y},{t.p[2].x,t.p[2].y},
                              t.white?IM_COL32_WHITE:rgba(6,14,40));
    }
}

void command_cursor(float x, float y, float w, float h, float scale) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float k = g_overlay_scale, t = std::max(2.0f, 2 * scale * k), r = 2 * scale * k;
    const ImVec2 lo(x * k + t / 2, y * k + t / 2), hi((x + w) * k - t / 2, (y + h) * k - t / 2);
    dl->AddRect(lo, hi, rgba(6, 14, 40), r, 0, t + 2);
    dl->AddRect(lo, hi, kYellow, r, 0, t);
}

// ---- The player's controls in the game's own pictures (control_words.h) ------------------------------

namespace {

struct ControlCard {
    const char* title;
    const char* shown;     // the controls drawn large
    const char* lines[2];  // sentences with {A}, {MOVE}..., nullptr for none
    bool burst = false;    // red, as the game's burning phase
};

// A sentence that names the T sign, with the letter of another cartridge: a T that is not part of a word.
std::string with_sign(const char* text, char letter) {
    std::string out = text;
    const auto in_word = [&](size_t i) { return i < out.size() && (std::isalnum(static_cast<unsigned char>(out[i])) || out[i] == '{'); };
    for (size_t i = 0; i < out.size(); i++) {
        if (out[i] == 'T' && !in_word(i + 1) && (i == 0 || !in_word(i - 1))) out[i] = letter;
    }
    return out;
}

// What each card says: true for the buttons (docs/features/BUTTON-PLAY.md).
ControlCard control_card(ControlPicture what) {
    switch (what) {
        case ControlPicture::Move:
            return {L("Moving"), "{MOVE}", {L("Run with {MOVE}: a yellow arrow marks the player you control."),
                                            L("Hold {Y} and use {MOVE} to look around the pitch.")}};
        case ControlPicture::Intercept:
            return {L("Tip!"), "{MOVE}{A}", {L("Cut off a pass: run into its path with {MOVE}, or go for the ball with {A}."),
                                             L("{X} gives you the next player.")}};
        case ControlPicture::Pass:
            return {L("Pass"), "{MOVE}{A}", {L("Hold {MOVE} towards a teammate and press {A}."),
                                             L("Without a direction, the ball goes to the best placed one.")}};
        case ControlPicture::PassAndGo:
            return {L("Tip!"), "{MOVE}{A}", {L("Keep running with {MOVE} and pass with {A} to keep the ball moving."), nullptr}};
        case ControlPicture::Plan:
            return {L("One step ahead"), "{MOVE}{A}", {L("The match waits while you choose with {MOVE} and {A}: take your time."),
                                                       L("At a time-out, hold {R} and use {MOVE} to place a teammate.")}};
        case ControlPicture::Shoot:
            return {L("Shot"), "{B}", {L("Close to the goal, shoot with {B}!"), nullptr}};
        case ControlPicture::Force:
            return {L("Dribble"), "{MOVE}{A}", {L("An opponent sticks to you? Turn away with {MOVE} or pass with {A}."), nullptr}};
        case ControlPicture::Sprint:
            return {L("Sprint"), "{A}", {L("When a pass with {A} lands a little too far, your player runs to get it."), nullptr}};
        case ControlPicture::Special:
            return {L("Special techniques"), "{X}", {L("In a duel, {X} opens the techniques: choose with {MOVE}, then {A}."),
                                                     L("They use up TP.")}};
        case ControlPicture::TimeOut:
            return {L("Time-out"), "{SELECT}", {L("{SELECT} stops the match so you can give orders."),
                                                L("Hold {R} and use {MOVE} to move a player, {X} for the next one.")}};
        case ControlPicture::Walk:
            return {L("Walking around"), "{MOVE}{B}", {L("Walk with {MOVE}."), L("Hold {B} at the same time to run.")}};
        case ControlPicture::Menu:
            return {L("The menu"), "{X}", {L("{X} opens the menu: your players, your items, your formation, the save."), nullptr}};
        case ControlPicture::Talk:
            return {L("Talk and examine"), "{A}", {L("Walk up to someone and press {A} to talk."),
                                                   L("{A} also examines some of the things around you.")}};
        case ControlPicture::Recap:
            return {L("In short"), "{MOVE}{A}{B}", {L("In a match: {MOVE} to run, {A} to pass, {B} to shoot."),
                                                    L("Everywhere else: {MOVE} to walk or choose, {A} to confirm, {B} to go back.")}};
        case ControlPicture::Swap:
            return {L("Two faces"), "{L}{R}", {L("In the formation, pick the player with the arrow sign, then press {L} or {R}: his attitude changes."),
                                               nullptr}};
        case ControlPicture::LongShot:
            return {L("The T sign"), "{B}", {L("When the T shows, {B} shoots from anywhere on the pitch."),
                                             L("Techniques with the T sign are made for it.")}};
        case ControlPicture::LongShotS: {  // the same card: an S on the pitch, an L on the techniques
            static std::string texts[3];
            const ControlCard t = control_card(ControlPicture::LongShot);
            texts[0] = with_sign(t.title, 'S'), texts[1] = with_sign(t.lines[0], 'S'), texts[2] = with_sign(t.lines[1], 'L');
            return {texts[0].c_str(), t.shown, {texts[1].c_str(), texts[2].c_str()}};
        }
        case ControlPicture::Burst:
            return {L("Burning phase"), "{L}{R}", {L("Hold {L} or {R} to start the burning phase!"), L("Only once a match!")}, true};
        default: return {};
    }
}

// A control of the player, by the name of its DS button; "MOVE": the four directions.
struct ControlGlyph {
    std::vector<InputView> views;  // MOVE on a keyboard: left to right, up, left, down, right
    bool pad = false, move = false;
    bool stick = false;  // MOVE on a gamepad: a stick, not only the d-pad
};

ControlGlyph control_glyph(const char* button) {
    ControlGlyph g;
    g.pad = pad_hints();
    g.move = std::strcmp(button, "MOVE") == 0;
    const Family family = family_of(connected_pad());
    static const char* const kDirections[] = {"UP", "LEFT", "DOWN", "RIGHT"};
    for (int i = 0; i < (g.move ? 4 : 1); i++) {
        const std::vector<std::string> bound = list_items(get(binding_section(g.pad), g.move ? kDirections[i] : button));
        if (bound.empty()) return {{}, g.pad, g.move};
        for (const std::string& b : bound) g.stick |= b.starts_with("lefty") || b.starts_with("righty");
        g.views.push_back(input_view(bound.front(), g.pad, family));
    }
    return g;
}

// A sign for the keys whose name is long, drawn in a square of `r` around c. False: write the name.
bool key_sign(ImDrawList* dl, ImVec2 c, float r, const std::string& name, ImU32 ink) {
    const float w = std::max(1.0f, r * 0.24f);
    if (name == L("Enter")) {
        const ImVec2 p[3] = {{c.x + r * 0.7f, c.y - r * 0.6f}, {c.x + r * 0.7f, c.y + r * 0.2f}, {c.x - r * 0.3f, c.y + r * 0.2f}};
        dl->AddPolyline(p, 3, ink, 0, w);
        dl->AddTriangleFilled(ImVec2(c.x - r * 0.8f, c.y + r * 0.2f), ImVec2(c.x - r * 0.2f, c.y - r * 0.3f), ImVec2(c.x - r * 0.2f, c.y + r * 0.7f), ink);
        return true;
    }
    if (name == L("Space")) {
        const ImVec2 p[4] = {{c.x - r * 0.75f, c.y}, {c.x - r * 0.75f, c.y + r * 0.45f}, {c.x + r * 0.75f, c.y + r * 0.45f}, {c.x + r * 0.75f, c.y}};
        dl->AddPolyline(p, 4, ink, 0, w);
        return true;
    }
    if (name == L("Left Shift") || name == L("Right Shift")) {
        const ImVec2 p[7] = {{c.x, c.y - r * 0.8f}, {c.x + r * 0.8f, c.y}, {c.x + r * 0.35f, c.y}, {c.x + r * 0.35f, c.y + r * 0.7f},
                             {c.x - r * 0.35f, c.y + r * 0.7f}, {c.x - r * 0.35f, c.y}, {c.x - r * 0.8f, c.y}};
        dl->AddPolyline(p, 7, ink, ImDrawFlags_Closed, w * 0.8f);
        return true;
    }
    if (name == L("Backspace")) {
        dl->AddLine(ImVec2(c.x - r * 0.4f, c.y), ImVec2(c.x + r * 0.8f, c.y), ink, w);
        dl->AddTriangleFilled(ImVec2(c.x - r * 0.85f, c.y), ImVec2(c.x - r * 0.25f, c.y - r * 0.5f), ImVec2(c.x - r * 0.25f, c.y + r * 0.5f), ink);
        return true;
    }
    return false;
}

// A key, or a shoulder button, filling a box: its name made smaller until it fits.
void control_box(ImDrawList* dl, ImVec2 lo, ImVec2 hi, const InputView& v, bool pad) {
    const float h = hi.y - lo.y, t = std::max(1.0f, h * 0.07f);
    dl->AddRectFilled(lo, hi, pad ? rgba(17, 24, 46) : rgba(22, 36, 74), h * 0.22f);
    dl->AddRect(lo, hi, pad ? rgba(255, 255, 255, 0.45f) : rgba(140, 175, 240), h * 0.22f, 0, t);
    const ImVec2 c((lo.x + hi.x) / 2, (lo.y + hi.y) / 2);
    if (!pad && key_sign(dl, c, h * 0.36f, v.text, IM_COL32_WHITE)) return;
    const std::string text = v.text.empty() ? v.caption : v.caption.empty() ? v.text : v.text + v.caption;
    ImFont* font = has_arrow(text.c_str()) ? g_fonts.label : g_fonts.bold;
    const ImVec2 unit = text_size(font, 10, text.c_str());
    const float room = hi.x - lo.x - 4 * t;
    const float css = 10 * std::min(h * 0.92f / std::max(1.0f, unit.y), room / std::max(1.0f, unit.x));
    const ImVec2 ts = text_size(font, css, text.c_str());
    text_at(dl, font, css, ImVec2(c.x - ts.x / 2, c.y - ts.y / 2), IM_COL32_WHITE, text.c_str());
}

void stick_glyph(ImDrawList* dl, ImVec2 c, float r) {
    dl->AddCircleFilled(c, r, rgba(17, 24, 46), 28);
    dl->AddCircle(c, r, rgba(255, 255, 255, 0.45f), 28, std::max(1.0f, r * 0.1f));
    const float a = r * 0.82f, b = r * 0.6f, d = r * 0.18f;
    dl->AddTriangleFilled(ImVec2(c.x, c.y - a), ImVec2(c.x + d, c.y - b), ImVec2(c.x - d, c.y - b), IM_COL32_WHITE);
    dl->AddTriangleFilled(ImVec2(c.x, c.y + a), ImVec2(c.x - d, c.y + b), ImVec2(c.x + d, c.y + b), IM_COL32_WHITE);
    dl->AddTriangleFilled(ImVec2(c.x - a, c.y), ImVec2(c.x - b, c.y - d), ImVec2(c.x - b, c.y + d), IM_COL32_WHITE);
    dl->AddTriangleFilled(ImVec2(c.x + a, c.y), ImVec2(c.x + b, c.y + d), ImVec2(c.x + b, c.y - d), IM_COL32_WHITE);
    dl->AddCircleFilled(c, r * 0.42f, rgba(70, 90, 140), 24);
    dl->AddCircle(c, r * 0.42f, rgba(255, 255, 255, 0.6f), 24, std::max(1.0f, r * 0.07f));
}

// The width of a control `h` high, and drawing it from x on the line cy.
float control_width(const ControlGlyph& g, float h) {
    if (g.move) return g.pad ? h : 4 * h + 3 * h * 0.12f;
    if (g.views.empty()) return h;
    const InputView& v = g.views[0];
    if (v.kind == InputView::Kind::Face || v.kind == InputView::Kind::Dpad) return h;
    const std::string text = v.text + v.caption;
    const ImVec2 unit = text_size(g_fonts.bold, 10, text.c_str());
    const bool sign = !g.pad && (text == L("Enter") || text == L("Space") || text == L("Left Shift") || text == L("Right Shift") || text == L("Backspace"));
    return std::max(h, sign ? h * 1.5f : unit.x * h * 0.75f / std::max(1.0f, unit.y) + h * 0.5f);
}

void draw_control(ImDrawList* dl, float x, float cy, float h, const ControlGlyph& g) {
    if (g.views.empty()) return;
    const float saved = g_u;
    if (g.move && g.pad) {
        if (g.stick) stick_glyph(dl, ImVec2(x + h / 2, cy), h / 2);
        else g_u = h / 22, draw_dpad(dl, ImVec2(x + h / 2, cy), -2);
    } else if (g.move) {
        for (size_t i = 0; i < g.views.size(); i++) {
            const float left = x + float(i) * h * 1.12f;
            control_box(dl, ImVec2(left, cy - h / 2), ImVec2(left + h, cy + h / 2), g.views[i], false);
        }
    } else if (g.views[0].kind == InputView::Kind::Face) {
        g_u = h / 20;
        draw_face(dl, ImVec2(x + h / 2, cy), family_of(connected_pad()), g.views[0].position);
    } else if (g.views[0].kind == InputView::Kind::Dpad) {
        g_u = h / 22;
        draw_dpad(dl, ImVec2(x + h / 2, cy), g.views[0].position);
    } else {
        control_box(dl, ImVec2(x, cy - h / 2), ImVec2(x + control_width(g, h), cy + h / 2), g.views[0], g.pad);
    }
    g_u = saved;
}

// A sentence with its controls, in rows `w` wide from (x, y); measured only without `dl`. Its height.
float control_text(ImDrawList* dl, float x, float y, float w, float css, float row, const char* text, ImU32 ink, float* widest = nullptr) {
    struct Piece {
        std::string word;
        ControlGlyph glyph;
        bool control = false;
        float width = 0;
        bool space = false;  // before it
    };
    std::vector<Piece> pieces;
    const float glyph_h = row * 0.82f, blank = text_size(g_fonts.label, css, "n").x * 0.55f;
    bool space = false;
    // Japanese has no spaces: a row may be cut before any of its characters but these.
    static constexpr const char* const kNeverFirst[] = {"、", "。", "！", "ー", "ッ", "ャ", "ュ", "ョ", "っ", "ゃ", "ゅ", "ょ"};
    const auto never_first = [&](const char* at) {
        return std::any_of(std::begin(kNeverFirst), std::end(kNeverFirst), [&](const char* c) { return std::strncmp(at, c, 3) == 0; });
    };
    for (const char* p = text; *p;) {
        if (*p == ' ') {
            space = true, p++;
            continue;
        }
        Piece piece;
        piece.space = space;
        space = false;
        const char* end = *p == '{' ? std::strchr(p, '}') : nullptr;
        if (end) {
            piece.control = true;
            piece.glyph = control_glyph(std::string(p + 1, end).c_str());
            piece.width = control_width(piece.glyph, glyph_h);
            p = end + 1;
        } else {
            const char* from = p;
            if (uint8_t(*p) >= 0xE3 && uint8_t(*p) <= 0xE9) {
                p += 3;
                while (never_first(p)) p += 3;
            } else {
                while (*p && *p != ' ' && *p != '{' && !(uint8_t(*p) >= 0xE3 && uint8_t(*p) <= 0xE9)) p++;
                if (p == from) p++;
            }
            piece.word.assign(from, p);
            piece.width = text_size(g_fonts.label, css, piece.word.c_str()).x;
        }
        pieces.push_back(std::move(piece));
    }
    float pen = 0;
    int rows = 1;
    for (size_t i = 0; i < pieces.size(); i++) {
        const float gap = pieces[i].space && pen > 0 ? blank : 0;
        // A mark glued to a control ("{A}.") goes with it.
        float need = pieces[i].width;
        if (i + 1 < pieces.size() && !pieces[i + 1].space && pieces[i + 1].word.size() <= 3) need += pieces[i + 1].width;
        if (pen > 0 && pen + gap + need > w && (pieces[i].space || pieces[i].control || pieces[i].word.size() >= 3)) {
            pen = 0, rows++;
        } else {
            pen += gap;
        }
        if (dl) {
            const float cy = y + (float(rows) - 0.5f) * row;
            if (pieces[i].control) {
                draw_control(dl, x + pen, cy, glyph_h, pieces[i].glyph);
            } else {
                const ImVec2 ts = text_size(g_fonts.label, css, pieces[i].word.c_str());
                text_at(dl, g_fonts.label, css, ImVec2(x + pen, cy - ts.y / 2), ink, pieces[i].word.c_str());
            }
        }
        pen += pieces[i].width;
        if (widest) *widest = std::max(*widest, pen);
    }
    return float(rows) * row;
}

// Our card's ground: the menus' navy, a pitch and a ball in thin lines.
void card_ground(ImDrawList* dl, ImVec2 lo, ImVec2 hi, ImVec2 o, float s, bool burst) {
    const auto at = [&](float x, float y) { return ImVec2(o.x + x * s, o.y + y * s); };
    const ImU32 top = burst ? rgba(96, 16, 26) : rgba(14, 38, 98), bottom = burst ? rgba(40, 6, 14) : rgba(5, 13, 40);
    dl->AddRectFilledMultiColor(lo, hi, top, top, bottom, bottom);
    const ImU32 line = burst ? rgba(255, 150, 110, 0.20f) : rgba(120, 190, 255, 0.20f);
    const float t = std::max(1.0f, s);
    // The pitch seen from behind the goal.
    dl->AddLine(at(-10, 192), at(70, 62), line, t);
    dl->AddLine(at(266, 192), at(186, 62), line, t);
    dl->AddLine(at(70, 62), at(186, 62), line, t);
    dl->AddLine(at(36, 118), at(220, 118), line, t);
    dl->AddEllipse(at(128, 118), ImVec2(38 * s, 17 * s), line, 0, 40, t);
    dl->AddLine(at(98, 62), at(92, 76), line, t);
    dl->AddLine(at(158, 62), at(164, 76), line, t);
    dl->AddLine(at(92, 76), at(164, 76), line, t);
}

void card_ball(ImDrawList* dl, ImVec2 c, float r) {
    dl->AddCircleFilled(c, r, rgba(240, 246, 255), 36);
    const auto on = [&](float angle, float d) { return ImVec2(c.x + std::cos(angle) * d * r, c.y + std::sin(angle) * d * r); };
    ImVec2 five[5];
    for (int i = 0; i < 5; i++) five[i] = on(-1.5708f + float(i) * 1.2566f, 0.36f);
    dl->AddConvexPolyFilled(five, 5, rgba(18, 34, 82));
    const float t = std::max(1.0f, r * 0.09f);
    for (int i = 0; i < 5; i++) {
        const float a = -1.5708f + float(i) * 1.2566f;
        dl->AddLine(five[i], on(a, 0.72f), rgba(18, 34, 82), t);
        const ImVec2 edge[3] = {on(a - 0.34f, 0.94f), on(a, 0.70f), on(a + 0.34f, 0.94f)};
        dl->AddTriangleFilled(edge[0], edge[1], edge[2], rgba(18, 34, 82));
    }
    dl->AddCircle(c, r, rgba(18, 34, 82), 36, t);
}

void card_title(ImDrawList* dl, ImVec2 o, float s, const char* title, int page, int pages, bool burst) {
    const auto at = [&](float x, float y) { return ImVec2(o.x + x * s, o.y + y * s); };
    const ImU32 left = burst ? rgba(190, 34, 34) : rgba(24, 78, 210), right = burst ? rgba(232, 84, 40) : rgba(42, 139, 255);
    dl->AddRectFilledMultiColor(at(0, 0), at(256, 30), left, right, right, left);
    dl->AddRectFilled(at(0, 30), at(256, 32), kYellow);
    char number[16] = "";
    if (pages > 0) std::snprintf(number, sizeof number, "%d/%d", page, pages);
    g_u = s;
    const ImVec2 ns = text_size(g_fonts.heavy, 12, number);
    const float room = (pages > 0 ? 236 - ns.x / s : 244) * s;
    ImVec2 ts = text_size(g_fonts.heavy, 17, title);
    const float css = 17 * std::min(1.0f, room / std::max(1.0f, ts.x));
    ts = text_size(g_fonts.heavy, css, title);
    const float x = pages > 0 ? std::min((256 * s - ts.x) / 2, room + 4 * s - ts.x) : (256 * s - ts.x) / 2;
    text_at(dl, g_fonts.heavy, css, ImVec2(o.x + std::max(6 * s, x) + s, o.y + 15 * s - ts.y / 2 + s), rgba(5, 13, 40, 0.7f), title);
    text_at(dl, g_fonts.heavy, css, ImVec2(o.x + std::max(6 * s, x), o.y + 15 * s - ts.y / 2), IM_COL32_WHITE, title);
    if (pages > 0) text_at(dl, g_fonts.heavy, 12, ImVec2(o.x + 248 * s - ns.x, o.y + 15 * s - ns.y / 2), kSkInk, number);
}

// "Match time!": what each of the player's controls does, instead of "take out your stylus".
void announce_card(ImDrawList* dl, ImVec2 o, float s, bool burst) {
    const auto at = [&](float x, float y) { return ImVec2(o.x + x * s, o.y + y * s); };
    card_ball(dl, at(222, 60), 20 * s);
    card_title(dl, o, s, L("Match time!"), 0, 0, false);
    const struct {
        const char* button;
        const char* text;
    } rows[] = {{"MOVE", L("Run")},          {"A", L("Pass, go for the ball")}, {"B", L("Shoot")},
                {"X", L("Next player, techniques")}, {"SELECT", L("Time-out")},         {"L", L("Hold: burning phase")}};
    g_u = s;
    const float h = 15 * s, step = 20.5f * s;
    float column = 0;
    ControlGlyph glyphs[6];
    const int count = burst ? 6 : 5;
    for (int i = 0; i < count; i++) glyphs[i] = control_glyph(rows[i].button), column = std::max(column, control_width(glyphs[i], h));
    const float x = o.x + 12 * s;
    for (int i = 0; i < count; i++) {
        const float cy = o.y + 47 * s + float(i) * step;
        draw_control(dl, x + (column - control_width(glyphs[i], h)) / 2, cy, h, glyphs[i]);
        const float room = o.x + (i == 0 || i == 1 ? 196 : 250) * s - x - column - 9 * s;
        ImVec2 ts = text_size(g_fonts.label, 12.5f, rows[i].text);
        const float css = 12.5f * std::min(1.0f, room / std::max(1.0f, ts.x));
        ts = text_size(g_fonts.label, css, rows[i].text);
        text_at(dl, g_fonts.label, css, ImVec2(x + column + 9 * s, cy - ts.y / 2), IM_COL32_WHITE, rows[i].text);
    }
    const char* go = L("{A} to continue");
    control_text(dl, x, o.y + 170 * s, 160 * s, 12, 17 * s, go, kYellow);
}

void lesson_card(ImDrawList* dl, ImVec2 o, float s, const ControlCard& card, int page, int pages) {
    card_title(dl, o, s, card.title, page, pages, card.burst);
    g_u = s;
    // The controls, large, in the middle of the pitch.
    std::vector<ControlGlyph> glyphs;
    for (const char* p = card.shown; *p; p = std::strchr(p, '}') + 1) glyphs.push_back(control_glyph(std::string(p + 1, std::strchr(p, '}')).c_str()));
    const float h = 34 * s, gap = 12 * s;
    float width = -gap;
    for (const ControlGlyph& g : glyphs) width += control_width(g, h) + gap;
    const float k = std::min(1.0f, 232 * s / width);
    if (!card.lines[1] && width < 140 * s) card_ball(dl, ImVec2(o.x + 224 * s, o.y + 60 * s), 15 * s);
    float x = o.x + (256 * s - width * k) / 2;
    for (const ControlGlyph& g : glyphs) {
        draw_control(dl, x, o.y + 60 * s, h * k, g);
        x += (control_width(g, h) + gap) * k;
    }
    // The sentences in a panel below, smaller when a language needs more rows.
    constexpr float kTop = 86, kBottom = 186;
    for (float css = 13; css >= 8; css -= 0.5f) {
        // The letters have a smallest size: on a very small screen, the first sentence only.
        const float row = std::max(css * 1.42f * s, text_size(g_fonts.label, css, "Ag").y * 1.05f), w = 224 * s;
        const float h1 = control_text(nullptr, 0, 0, w, css, row, card.lines[0], 0);
        float h2 = card.lines[1] ? control_text(nullptr, 0, 0, w, css, row, card.lines[1], 0) + 5 * s : 0;
        if (h1 + h2 > (kBottom - kTop - 12) * s) {
            if (css > 8) continue;
            h2 = 0;
        }
        const float top = o.y + (kTop + (kBottom - kTop) / 2) * s - (h1 + h2) / 2;
        dl->AddRectFilled(ImVec2(o.x + 8 * s, top - 7 * s), ImVec2(o.x + 248 * s, top + h1 + h2 + 7 * s), rgba(4, 12, 38, 0.72f), 5 * s);
        control_text(dl, o.x + 16 * s, top, w, css, row, card.lines[0], IM_COL32_WHITE);
        if (h2 > 0) control_text(dl, o.x + 16 * s, top + h1 + 5 * s, w, css, row, card.lines[1], kSkInk);
        break;
    }
}

// A message of the game that names the DS, in our words: over the field on a dark strip, else on its own ground.
void control_note(ImDrawList* dl, ImVec2 lo, ImVec2 hi, const ControlMark& mark) {
    if (mark.what == ControlPicture::Hand) {  // "touch here": an arrow towards the words
        const int c = mark.ground;
        dl->AddRectFilled(lo, hi, rgba((c & 31) * 255 / 31, (c >> 5 & 31) * 255 / 31, (c >> 10 & 31) * 255 / 31));
        const float x = lo.x + (hi.x - lo.x) * 0.3f, cy = (lo.y + hi.y) / 2, r = (hi.y - lo.y) * 0.32f;
        dl->AddTriangleFilled(ImVec2(x, cy - r), ImVec2(x + r * 1.5f, cy), ImVec2(x, cy + r), kYellow);
        return;
    }
    const char* text = "";
    bool strip = false, yellow = false;
    switch (mark.what) {
        case ControlPicture::Kick: text = L("Aim with {MOVE}, {A} sends the ball"), strip = true; break;
        case ControlPicture::CancelPass: text = L("{B} cancels the pass"), strip = true; break;
        case ControlPicture::Loading: text = L("Loading..."); break;
        case ControlPicture::Saving: text = L("Saving... Do not close the game."); break;
        case ControlPicture::LoadFailed: text = L("The save could not be read. Restart the game."); break;
        case ControlPicture::SaveFailed: text = L("The save could not be written. Restart the game."); break;
        case ControlPicture::RunButton: text = L("With {B}:"), yellow = true; break;
        case ControlPicture::Settings: text = L("Change the sound and what {B} does."); break;
        default: return;
    }
    const float px = (hi.y - lo.y) / float(std::max<int>(1, mark.h));
    const int c = mark.ground;
    if (strip) dl->AddRectFilled(ImVec2(lo.x, lo.y - px), ImVec2(hi.x, hi.y + px), rgba(8, 18, 50), 4 * px);
    else dl->AddRectFilled(lo, hi, rgba((c & 31) * 255 / 31, (c >> 5 & 31) * 255 / 31, (c >> 10 & 31) * 255 / 31));
    g_u = px;
    const float room = hi.x - lo.x - 8 * px;
    for (float css = 11.5f; css >= 6; css -= 0.5f) {
        const float row = css * 1.42f * px;
        float widest = 0;
        const float height = control_text(nullptr, 0, 0, room, css, row, text, 0, &widest);
        if (css > 6 && (height > hi.y - lo.y + 2 * px || widest > room || (strip && height > row * 1.5f))) continue;
        control_text(dl, (lo.x + hi.x - widest) / 2, (lo.y + hi.y - height) / 2, room, css, row, text, yellow ? kYellow : IM_COL32_WHITE);
        break;
    }
}

const char* control_letter(ControlPicture what) {
    static const char* const kNames[] = {"A", "B", "X", "Y", "L", "R"};
    const int i = int(what) - int(ControlPicture::A);
    return i >= 0 && i < 6 ? kNames[i] : "";
}

}  // namespace

std::string control_word(Config& config, const char* button) {
    if (!g_session.config) g_session.config = &config;
    const ControlGlyph g = control_glyph(button);
    if (g.views.empty()) return {};
    if (g.move) {
        if (g.pad) return g.stick ? L("the stick") : L("the D-pad");
        if (g.views[0].text == kArrows[0]) return L("the arrow keys");
        std::string out;
        for (const InputView& v : g.views) out += (out.empty() ? "" : " ") + v.text;
        return out;
    }
    const InputView& v = g.views[0];
    if (v.kind == InputView::Kind::Face) {
        static const char* const kNames[3][4] = {{"A", "B", "X", "Y"}, {"×", "○", "□", "△"}, {"B", "A", "Y", "X"}};
        return kNames[int(family_of(connected_pad()))][v.position];
    }
    if (v.kind == InputView::Kind::Dpad) return std::string(L("D-pad ")) + kArrows[v.position];
    return v.caption.empty() ? v.text : v.text.empty() ? v.caption : v.text + " " + v.caption;
}

void stylus_used(bool used) { g_stylus_last = used; }
bool stylus_used_last() { return g_stylus_last; }

void control_picture(Config& config, const ControlMark& mark, const SDL_FRect& at, const SDL_FRect& clip) {
    if (!g_session.config) g_session.config = &config;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float saved_u = g_u;
    const float k = g_overlay_scale;
    const ImVec2 lo(at.x * k, at.y * k), hi((at.x + at.w) * k, (at.y + at.h) * k);
    // A button may pass its place by a pixel, except where another screen covers it.
    const bool whole = clip.x == at.x && clip.y == at.y && clip.w == at.w && clip.h == at.h;
    const float out = whole && mark.what < ControlPicture::Announce ? 2 * (hi.y - lo.y) / float(mark.h) : 0;
    const int first = dl->VtxBuffer.Size;
    dl->PushClipRect(ImVec2(clip.x * k - out, clip.y * k - out), ImVec2((clip.x + clip.w) * k + out, (clip.y + clip.h) * k + out));
    if (mark.what >= ControlPicture::Announce) {
        // Some layouts stretch a screen: our card keeps its shape, from the top, and its ground fills the rest.
        const float s = std::min((hi.x - lo.x) / 256, (hi.y - lo.y) / 192);
        const ImVec2 o((lo.x + hi.x) / 2 - 128 * s, lo.y);
        const ControlCard card = control_card(mark.what);
        card_ground(dl, lo, hi, o, s, card.burst);
        const bool match_time = mark.what == ControlPicture::Announce || mark.what == ControlPicture::AnnounceAuto;
        if (match_time) announce_card(dl, o, s, mark.what == ControlPicture::Announce);
        else lesson_card(dl, o, s, card, mark.page, mark.pages);
        if (mark.light < 0.97f) dl->AddRectFilled(lo, hi, rgba(0, 0, 0, 1 - std::max(0.0f, mark.light)));
    } else if (mark.what >= ControlPicture::Kick) {
        control_note(dl, lo, hi, mark);
    } else {
        const ControlGlyph g = control_glyph(control_letter(mark.what));
        const bool tab = mark.what == ControlPicture::L || mark.what == ControlPicture::R;
        if (tab) {  // on the tab's own ground, with its arrow
            const int c = mark.ground;
            const float px = (hi.y - lo.y) / float(mark.h), side = (hi.y - lo.y) * 0.55f;
            dl->AddRectFilled(lo, hi, rgba((c & 31) * 255 / 31, (c >> 5 & 31) * 255 / 31, (c >> 10 & 31) * 255 / 31));
            const float cy = (lo.y + hi.y) / 2, a = side * 0.7f;
            const bool left = mark.what == ControlPicture::L;
            const float tip = left ? lo.x : hi.x, base = left ? lo.x + a : hi.x - a;
            if (left) dl->AddTriangleFilled(ImVec2(tip, cy), ImVec2(base, cy - a), ImVec2(base, cy + a), IM_COL32_WHITE);
            else dl->AddTriangleFilled(ImVec2(tip, cy), ImVec2(base, cy + a), ImVec2(base, cy - a), IM_COL32_WHITE);
            const float bx = left ? base + px : lo.x, ex = left ? hi.x : base - px;
            if (!g.views.empty()) control_box(dl, ImVec2(bx, lo.y - px), ImVec2(ex, hi.y + px), g.views[0], g.pad);
        } else if (!g.views.empty()) {
            const float r = (hi.x - lo.x) / 2;
            const ImVec2 c((lo.x + hi.x) / 2, (lo.y + hi.y) / 2);
            if (g.views[0].kind == InputView::Kind::Face || g.views[0].kind == InputView::Kind::Dpad) {
                dl->AddCircleFilled(c, r * 1.04f, rgba(17, 24, 46), 28);
                draw_control(dl, c.x - r, c.y, 2 * r, g);
            } else {
                control_box(dl, lo, hi, g.views[0], g.pad);
            }
            if (mark.light < 0.97f) dl->AddRectFilled(lo, hi, rgba(0, 0, 0, std::min(0.55f, 1.6f * (1 - mark.light))), r * 0.6f);
        }
    }
    dl->PopClipRect();
    // A message goes to black with the screen, and appears or goes faster than the original, never seen under it.
    const bool note = mark.what >= ControlPicture::Kick && mark.what < ControlPicture::Announce;
    if (mark.shown < 1 || (note && mark.light < 1)) {
        const uint32_t part = uint32_t(256 * std::min(1.0f, 3 * mark.shown));
        const uint32_t light = note ? uint32_t(256 * std::clamp(mark.light, 0.0f, 1.0f)) : 256;
        for (int i = first; i < dl->VtxBuffer.Size; i++) {
            const ImU32 c = dl->VtxBuffer[i].col;
            const auto scaled = [&](int shift, uint32_t by) { return ((c >> shift & 255) * by >> 8) << shift; };
            dl->VtxBuffer[i].col = scaled(IM_COL32_R_SHIFT, light) | scaled(IM_COL32_G_SHIFT, light) |
                                   scaled(IM_COL32_B_SHIFT, light) | scaled(IM_COL32_A_SHIFT, part);
        }
    }
    g_u = saved_u;
}

void slow_notice(int from, int to, float shown, bool below_popup) {
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const float pad = U(12), icon_size = U(30);
    char title[160], body[320];
    std::snprintf(title, sizeof title, L("The PC is not keeping up at ×%d"), from);
    std::snprintf(body, sizeof body, L("Frames come late and the sound cuts out. Open the menu to switch the 3D resolution to ×%d."), to);
    const float wrap = std::min(U(300), io.DisplaySize.x - icon_size - pad * 5);
    const ImVec2 t1 = text_size(g_fonts.label, 15, title, wrap), t2 = text_size(g_fonts.text, 13, body, wrap);
    const float text_width = std::max(t1.x, t2.x);
    const float width = std::min(icon_size + text_width + pad * 3, io.DisplaySize.x - pad * 2);
    const float height = std::max(icon_size, t1.y + U(2) + t2.y) + pad * 2;
    // Under the achievement's notice (44 + 2 * 12 high, at 12 from the top) when it is there.
    const float top = below_popup ? pad + U(44) + pad * 2 + pad : pad;
    const ImVec2 lo(io.DisplaySize.x - width - pad, top - (1 - shown) * (top + height));
    const ImVec2 hi(lo.x + width, lo.y + height);
    dl->AddRectFilledMultiColor(lo, hi, faded(rgba(10, 24, 62), 0.95f * shown), faded(rgba(10, 24, 62), 0.95f * shown),
                                faded(rgba(6, 14, 40), 0.97f * shown), faded(rgba(6, 14, 40), 0.97f * shown));
    dl->AddRect(lo, hi, faded(rgba(255, 210, 90, 0.35f), shown));
    const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.62f, lo.y), ImVec2(lo.x + width * 0.62f - U(6), lo.y + U(3)),
                             ImVec2(lo.x, lo.y + U(3))};
    dl->AddConvexPolyFilled(strip, 4, faded(kYellow, shown));
    icon(dl, "monitor", ImVec2(lo.x + pad + icon_size / 2, lo.y + height / 2), icon_size, faded(kYellow, shown),
         faded(rgba(6, 14, 40), shown));
    const float text_x = lo.x + pad * 2 + icon_size;
    const float text_y = lo.y + (height - t1.y - U(2) - t2.y) / 2;
    dl->PushClipRect(lo, ImVec2(hi.x - pad / 2, hi.y), true);
    text_at(dl, g_fonts.label, 15, ImVec2(text_x, text_y), faded(IM_COL32_WHITE, shown), title, wrap);
    text_at(dl, g_fonts.text, 13, ImVec2(text_x, text_y + t1.y + U(2)), faded(kSkInk, shown), body, wrap);
    dl->PopClipRect();
    g_u = saved_u;
}

namespace {
SDL_FRect notice_card(const char* title, const char* body, const char* icon_name, float shown, ImU32 accent, ImU32 top_col,
                 ImU32 bottom_col);
}

void chat_notice(const char* title, const char* body, const char* icon_name, float shown) {
    notice_card(title, body, icon_name, shown, rgba(255, 120, 110), rgba(40, 14, 24), rgba(22, 8, 16));
}

void replay_notice(const char* title, const char* body, float shown) {
    const auto rect = notice_card(title, body, "play", shown, kYellow, rgba(12, 30, 66), rgba(6, 16, 40));
    g_replay_notice_rect.update({rect.x,rect.y,rect.w,rect.h},shown);
}
bool replay_notice_hit(float x, float y) {
    return g_replay_notice_rect.hit(x,y);
}

namespace {
SDL_FRect notice_card(const char* title, const char* body, const char* icon_name, float shown, ImU32 accent, ImU32 top_col,
                 ImU32 bottom_col) {
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const float pad = U(12), icon_size = U(28);
    const float wrap = std::min(U(320), io.DisplaySize.x - icon_size - pad * 5);
    const ImVec2 t1 = text_size(g_fonts.label, 15, title, wrap), t2 = text_size(g_fonts.text, 13, body, wrap);
    const float text_width = std::max(t1.x, t2.x);
    const float width = std::min(icon_size + text_width + pad * 3, io.DisplaySize.x - pad * 2);
    const float height = std::max(icon_size, t1.y + U(2) + t2.y) + pad * 2;
    // Top centre, clear of the achievement and slowdown notices in the top corner.
    const float top = pad + U(18);
    const ImVec2 lo((io.DisplaySize.x - width) / 2, top - (1 - shown) * (top + height));
    const ImVec2 hi(lo.x + width, lo.y + height);
    dl->AddRectFilledMultiColor(lo, hi, faded(top_col, 0.95f * shown), faded(top_col, 0.95f * shown),
                                faded(bottom_col, 0.97f * shown), faded(bottom_col, 0.97f * shown));
    dl->AddRect(lo, hi, faded(accent, 0.4f * shown));
    const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.62f, lo.y), ImVec2(lo.x + width * 0.62f - U(6), lo.y + U(3)),
                             ImVec2(lo.x, lo.y + U(3))};
    dl->AddConvexPolyFilled(strip, 4, faded(accent, shown));
    icon(dl, icon_name, ImVec2(lo.x + pad + icon_size / 2, lo.y + height / 2), icon_size, faded(accent, shown),
         faded(bottom_col, shown));
    const float text_x = lo.x + pad * 2 + icon_size;
    const float text_y = lo.y + (height - t1.y - U(2) - t2.y) / 2;
    dl->PushClipRect(lo, ImVec2(hi.x - pad / 2, hi.y), true);
    text_at(dl, g_fonts.label, 15, ImVec2(text_x, text_y), faded(IM_COL32_WHITE, shown), title, wrap);
    text_at(dl, g_fonts.text, 13, ImVec2(text_x, text_y + t1.y + U(2)), faded(kSkInk, shown), body, wrap);
    dl->PopClipRect();
    g_u = saved_u;
    return {lo.x,lo.y,hi.x-lo.x,hi.y-lo.y};
}
}  // namespace

PhotoPanelAction photo_panel(PhotoPanelData& d) {
    PhotoPanelAction action = PhotoPanelAction::None;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    g_u = std::clamp(std::min(vp->Size.x / 1240, vp->Size.y / 700), 0.5f, 3.0f);
    ImGuiStyle& style = ImGui::GetStyle();
    style.FontScaleMain = 13 * 1.2f * g_u / (style.FontSizeBase * std::max(0.01f, style.FontScaleDpi));
    const float w = std::min(U(380), vp->Size.x * 0.42f);
    const ImVec2 pos(vp->Pos.x + vp->Size.x - w - U(14), vp->Pos.y + U(14));
    const ImVec2 size(w, vp->Size.y - U(28));
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(18), U(14)));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::Begin("##photo", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRectFullScreen();
    panel_back(dl, pos, ImVec2(pos.x + size.x, pos.y + size.y));
    dl->PopClipRect();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const char* title = L("PHOTO MODE");
    const ImVec2 ts = text_size(g_fonts.heavy, 24, title);
    text_at(dl, g_fonts.heavy, 24, at, kInk, title);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y + U(8)));
    // The actions first, always in sight; the settings scroll under them.
    if (sk(L("Save the photo"), nullptr, Tone::On, SkSize::Md, -1)) action = PhotoPanelAction::Save;
    ImGui::Dummy(ImVec2(1, U(2)));
    const float half = (ImGui::GetContentRegionAvail().x - U(8)) / 2;
    if (sk(L("Reset the camera"), nullptr, Tone::Glass, SkSize::Md, half)) action = PhotoPanelAction::Reset;
    ImGui::SameLine(0, U(8));
    if (sk(L("Back to the game"), nullptr, Tone::Red, SkSize::Md, half)) action = PhotoPanelAction::Close;

    section(L("CAMERA"));
    auto slider_row = [](const char* name, const char* id, float& value, float scale, int lo, int hi, int step,
                         const char* suffix) {
        int v = int(std::lround(value * scale));
        opt(name, nullptr, U(kSliderW), U(24), [&] {
            if (slider(id, v, lo, hi, step, suffix)) value = float(v) / scale;
        });
    };
    slider_row(L("Zoom"), "##zoom", d.zoom, 100, 35, 600, 5, " %");
    slider_row(L("Tilt"), "##roll", d.roll_deg, 1, -45, 45, 1, "°");
    opt(L("2D elements drawn in 3D"), L("Off: only the 3D scene, without the flat marks and menus."), U(kToggleW), U(kToggleH),
        [&] {
            bool shown = !d.hide_flat;
            if (toggle("##flat", shown)) d.hide_flat = !shown;
        });
    section(L("LOOK"));
    slider_row(L("Contrast"), "##contrast", d.contrast, 100, 50, 200, 5, " %");
    slider_row(L("Saturation"), "##saturation", d.saturation, 100, 0, 200, 5, " %");
    slider_row(L("Brightness"), "##brightness", d.brightness, 100, -50, 50, 2, " %");
    slider_row(L("Vignette"), "##vignette", d.vignette, 100, 0, 100, 5, " %");
    {
        const std::vector<std::string> tones = {L("None"), L("Black & white"), L("Sepia"), L("Warm"), L("Cold")};
        const ImVec2 box = seg_box(tones);
        opt(L("Tone"), nullptr, box.x, box.y, [&] {
            const int pressed = seg("##tone", tones, d.tone);
            if (pressed >= 0) d.tone = pressed;
        });
    }
    section(L("PHOTO"));
    opt(L("Touch screen"), L("The bottom screen under the photo."), U(kToggleW), U(kToggleH), [&] { toggle("##bottom", d.show_bottom); });
    {
        const std::vector<std::string> sizes = {"×1", "×2", "×3", "×4"};
        char desc[96];
        std::snprintf(desc, sizeof desc, L("%d × %d pixels"), d.out_w, d.out_h);
        const ImVec2 box = seg_box(sizes);
        opt(L("Size"), desc, box.x, box.y, [&] {
            const int pressed = seg("##size", sizes, d.size - 1);
            if (pressed >= 0) d.size = pressed + 1;
        });
    }
    note(d.keys.c_str());
    ImGui::End();
    return action;
}

// The online badge: a slim glass strip with a globe, the word in the tone's colour and the
// details, like the other notices but always on screen while the session lasts.
// Where the next notice under the online badge goes (its foot, this frame).
static float g_badge_foot = 0;
static int g_badge_frame = -1;
static bool g_badge_left = true;

void online_badge(const char* title, const char* detail, int tone, bool left, const char* notice) {
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const ImU32 accent = tone == 0 ? rgba(95, 211, 95) : tone == 1 ? kYellow : rgba(255, 120, 110);
    const float pad = U(8), icon_size = U(16), margin = U(10);
    const ImVec2 t1 = text_size(g_fonts.heavy, 12, title), t2 = text_size(g_fonts.text, 12, detail);
    const float width = std::min(pad * 3 + icon_size + t1.x + U(8) + t2.x, io.DisplaySize.x - margin * 2);
    const float height = std::max(icon_size, std::max(t1.y, t2.y)) + pad * 1.25f;
    const ImVec2 lo(left ? margin : io.DisplaySize.x - width - margin, margin);
    const ImVec2 hi(lo.x + width, lo.y + height);
    dl->AddRectFilledMultiColor(lo, hi, rgba(10, 24, 62, 0.88f), rgba(10, 24, 62, 0.88f), rgba(6, 14, 40, 0.92f),
                                rgba(6, 14, 40, 0.92f));
    dl->AddRect(lo, hi, faded(accent, 0.45f));
    dl->AddRectFilled(lo, ImVec2(lo.x + U(3), hi.y), accent);
    const float cy = (lo.y + hi.y) / 2;
    icon(dl, "globe", ImVec2(lo.x + pad + U(2) + icon_size / 2, cy), icon_size, accent, rgba(6, 14, 40));
    const float x = lo.x + pad * 2 + U(2) + icon_size;
    dl->PushClipRect(lo, ImVec2(hi.x - U(4), hi.y), true);
    text_at(dl, g_fonts.heavy, 12, ImVec2(x, cy - t1.y / 2), accent, title);
    text_at(dl, g_fonts.text, 12, ImVec2(x + t1.x + U(8), cy - t2.y / 2), kInk, detail);
    dl->PopClipRect();
    g_badge_foot = hi.y;
    g_badge_frame = ImGui::GetFrameCount();
    g_badge_left = left;
    if (notice && *notice) {  // the latest chat line or server notice, under the badge
        const float wrap = std::min(U(360), io.DisplaySize.x - margin * 2 - pad * 2);
        const ImVec2 t3 = text_size(g_fonts.text, 12, notice, wrap);
        const float w3 = t3.x + pad * 2, h3 = t3.y + pad;
        const ImVec2 lo3(left ? margin : io.DisplaySize.x - w3 - margin, hi.y + U(4));
        const ImVec2 hi3(lo3.x + w3, lo3.y + h3);
        dl->AddRectFilled(lo3, hi3, rgba(6, 14, 40, 0.85f));
        dl->AddRect(lo3, hi3, rgba(120, 190, 255, 0.25f));
        text_at(dl, g_fonts.text, 12, ImVec2(lo3.x + pad, lo3.y + pad / 2), kSkInk, notice, wrap);
        g_badge_foot = hi3.y;
    }
    corner_taken(left, g_badge_foot);
    g_u = saved_u;
}

void match_clock(const char* text, bool hurry, bool left) {
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const ImU32 accent = hurry ? rgba(255, 120, 110) : kYellow;
    const float pad = U(9), margin = U(10);
    const ImVec2 t = text_size(g_fonts.heavy, 13, text);
    const float top = g_badge_frame == ImGui::GetFrameCount() ? g_badge_foot + U(4) : margin;
    const ImVec2 lo(left ? margin : io.DisplaySize.x - t.x - pad * 2 - U(3) - margin, top);
    const ImVec2 hi(lo.x + t.x + pad * 2 + U(3), lo.y + t.y + pad);
    corner_taken(left, hi.y);
    dl->AddRectFilled(lo, hi, rgba(6, 14, 40, 0.92f));
    dl->AddRect(lo, hi, faded(accent, 0.6f));
    dl->AddRectFilled(lo, ImVec2(lo.x + U(3), hi.y), accent);
    text_at(dl, g_fonts.heavy, 13, ImVec2(lo.x + pad + U(3), lo.y + pad / 2), hurry ? accent : kInk, text);
    g_u = saved_u;
}

void fps_counter(double fps, bool page, const std::string& running) {
    if (fps < 0 && running.empty()) return;  // not measured yet
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(ImGui::GetIO());
    char number[16];
    std::snprintf(number, sizeof number, "%.0f FPS", fps);
    const char* text = running.empty() ? number : running.c_str();
    const float margin = U(10), pad = U(6);
    const ImVec2 t = text_size(g_fonts.heavy, 12, text);
    ImVec2 lo(margin, g_corner_frame == ImGui::GetFrameCount() ? g_corner_foot + U(4) : margin);
    const float middle = ImGui::GetIO().DisplaySize.x / 2;
    if (page) lo = ImVec2(g_page_timer_frame == ImGui::GetFrameCount() ? middle + U(2) : middle - t.x / 2 - pad, 0);  // a page has its title in the corner, and Formation a sentence just below
    const float inner = page ? U(1) : pad / 2;
    dl->AddRectFilled(lo, ImVec2(lo.x + t.x + pad * 2, lo.y + t.y + inner * 2), rgba(6, 14, 40, 0.72f), U(3));
    text_at(dl, g_fonts.heavy, 12, ImVec2(lo.x + pad, lo.y + inner), IM_COL32_WHITE, text);
    g_u = saved_u;
}

// The loading card of the online start: the game is hidden behind the project's navy glass, the
// globe in the middle, the title and a line under it, three dots going round.
void online_loading(const char* title, const char* detail, double t) {
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const ImVec2 size = io.DisplaySize;
    dl->AddRectFilledMultiColor(ImVec2(0, 0), size, rgba(10, 24, 62), rgba(10, 24, 62), rgba(4, 10, 30), rgba(4, 10, 30));
    const ImU32 accent = rgba(95, 211, 95);
    const float cx = size.x / 2, cy = size.y / 2;
    const float globe = U(42);
    icon(dl, "globe", ImVec2(cx, cy - U(48)), globe, accent, rgba(4, 10, 30));
    const ImVec2 t1 = text_size(g_fonts.heavy, 18, title);
    text_at(dl, g_fonts.heavy, 18, ImVec2(cx - t1.x / 2, cy), IM_COL32_WHITE, title);
    const float wrap = std::min(U(420), size.x - U(40));
    const ImVec2 t2 = text_size(g_fonts.text, 13, detail, wrap);
    text_at(dl, g_fonts.text, 13, ImVec2(cx - t2.x / 2, cy + t1.y + U(8)), kSkInk, detail, wrap);
    const float dots_y = cy + t1.y + t2.y + U(28);
    for (int i = 0; i < 3; i++) {
        const double phase = std::fmod(t * 1.5 - i * 0.2, 1.0);
        const float a = float(0.25 + 0.75 * std::max(0.0, std::sin(phase * 3.14159265)));
        dl->AddCircleFilled(ImVec2(cx + (i - 1) * U(14), dots_y), U(3.5f), faded(accent, a));
    }
    g_u = saved_u;
}

// The question of the online start, over the same card: two buttons, the chosen one lit. Returns
// 1 (yes) or 0 (no) when the mouse presses one, else -1.
int online_question(const char* title, const char* detail, const char* yes, const char* no, bool on_yes) {
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const ImVec2 size = io.DisplaySize;
    dl->AddRectFilledMultiColor(ImVec2(0, 0), size, rgba(10, 24, 62), rgba(10, 24, 62), rgba(4, 10, 30), rgba(4, 10, 30));
    const ImU32 accent = rgba(95, 211, 95);
    const float cx = size.x / 2, cy = size.y / 2;
    icon(dl, "globe", ImVec2(cx, cy - U(70)), U(42), accent, rgba(4, 10, 30));
    const float wrap = std::min(U(420), size.x - U(40));
    const ImVec2 t1 = text_size(g_fonts.heavy, 18, title, wrap);
    text_at(dl, g_fonts.heavy, 18, ImVec2(cx - t1.x / 2, cy - U(28)), IM_COL32_WHITE, title, wrap);
    const ImVec2 t2 = text_size(g_fonts.text, 13, detail, wrap);
    text_at(dl, g_fonts.text, 13, ImVec2(cx - t2.x / 2, cy - U(28) + t1.y + U(8)), kSkInk, detail, wrap);
    const float w = U(120), h = U(32), y = cy - U(28) + t1.y + t2.y + U(26);
    int pressed = -1;
    const auto button = [&](float x, const char* text, bool lit, int value) {
        const ImVec2 lo(x, y), hi(x + w, y + h);
        const bool over = io.MousePos.x >= lo.x && io.MousePos.x < hi.x && io.MousePos.y >= lo.y && io.MousePos.y < hi.y;
        dl->AddRectFilled(lo, hi, lit ? rgba(28, 122, 58) : rgba(16, 34, 80), U(4));
        dl->AddRect(lo, hi, lit || over ? accent : rgba(120, 190, 255, 0.35f), U(4), 0, lit ? U(1.6f) : U(1));
        const ImVec2 t = text_size(g_fonts.heavy, 14, text);
        text_at(dl, g_fonts.heavy, 14, ImVec2(x + (w - t.x) / 2, y + (h - t.y) / 2), IM_COL32_WHITE, text);
        if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) pressed = value;
    };
    button(cx - w - U(8), yes, on_yes, 1);
    button(cx + U(8), no, !on_yes, 0);
    g_u = saved_u;
    return pressed;
}

int card_list(const char* title, const char* detail, const std::vector<std::string>& lines, int chosen) {
    constexpr int kShown = 6;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const ImVec2 size = io.DisplaySize;
    dl->AddRectFilledMultiColor(ImVec2(0, 0), size, rgba(10, 24, 62), rgba(10, 24, 62), rgba(4, 10, 30), rgba(4, 10, 30));
    const ImU32 accent = rgba(95, 211, 95);
    const float cx = size.x / 2, wrap = std::min(U(420), size.x - U(40)), w = std::min(U(250), size.x - U(40)), h = U(26), step = h + U(5);
    const int count = int(lines.size()), shown = std::min(count, kShown), first = std::clamp(chosen - shown / 2, 0, count - shown);
    const ImVec2 t1 = text_size(g_fonts.heavy, 18, title, wrap), t2 = text_size(g_fonts.text, 13, detail, wrap);
    float y = std::max(U(10), (size.y - t1.y - t2.y - U(40) - step * float(shown)) / 2);
    text_at(dl, g_fonts.heavy, 18, ImVec2(cx - t1.x / 2, y), IM_COL32_WHITE, title, wrap);
    y += t1.y + U(8);
    text_at(dl, g_fonts.text, 13, ImVec2(cx - t2.x / 2, y), kSkInk, detail, wrap);
    y += t2.y + U(18);
    const auto more = [&](float at, float way) {  // there are other lines that way
        dl->AddTriangleFilled(ImVec2(cx - U(5), at - way * U(3)), ImVec2(cx + U(5), at - way * U(3)), ImVec2(cx, at + way * U(3)), accent);
    };
    if (first > 0) more(y - U(7), -1);
    int pressed = -1;
    for (int i = first; i < first + shown; i++, y += step) {
        const ImVec2 lo(cx - w / 2, y), hi(cx + w / 2, y + h);
        const bool lit = i == chosen, over = io.MousePos.x >= lo.x && io.MousePos.x < hi.x && io.MousePos.y >= lo.y && io.MousePos.y < hi.y;
        dl->AddRectFilled(lo, hi, lit ? rgba(28, 122, 58) : rgba(16, 34, 80), U(4));
        dl->AddRect(lo, hi, lit || over ? accent : rgba(120, 190, 255, 0.35f), U(4), 0, lit ? U(1.6f) : U(1));
        const ImVec2 t = text_size(g_fonts.heavy, 14, lines[size_t(i)].c_str());
        text_at(dl, g_fonts.heavy, 14, ImVec2(cx - t.x / 2, y + (h - t.y) / 2), IM_COL32_WHITE, lines[size_t(i)].c_str());
        if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) pressed = i;
    }
    if (first + shown < count) more(y + U(3), 1);
    g_u = saved_u;
    return pressed;
}

// The automatic save's notice: a slim glass pill with the save icon, in the top corner across
// from the badge and the achievements, so that they, the chat log and the small screen stay clear.
void online_saved(const char* text, float shown, bool left) {
    if (shown <= 0) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const ImU32 accent = rgba(95, 211, 95);
    const float pad = U(8), icon_size = U(15), margin = U(10);
    const ImVec2 t1 = text_size(g_fonts.label, 12, text);
    const float width = std::min(pad * 3 + icon_size + t1.x, io.DisplaySize.x - margin * 2);
    const float height = std::max(icon_size, t1.y) + pad * 1.25f;
    const bool under = g_badge_frame == ImGui::GetFrameCount();
    const float top = under ? g_badge_foot + U(4) : margin;
    const float slide = (1 - shown) * (under ? U(6) : height + margin);
    const ImVec2 lo(left ? margin : io.DisplaySize.x - width - margin, top - slide);
    const ImVec2 hi(lo.x + width, lo.y + height);
    corner_taken(left, hi.y);
    dl->AddRectFilledMultiColor(lo, hi, faded(rgba(10, 24, 62), 0.88f * shown), faded(rgba(10, 24, 62), 0.88f * shown),
                                faded(rgba(6, 14, 40), 0.92f * shown), faded(rgba(6, 14, 40), 0.92f * shown));
    dl->AddRect(lo, hi, faded(accent, 0.45f * shown));
    const float cy = (lo.y + hi.y) / 2;
    icon(dl, "save", ImVec2(lo.x + pad + icon_size / 2, cy), icon_size, faded(accent, shown), faded(rgba(6, 14, 40), shown));
    dl->PushClipRect(lo, ImVec2(hi.x - U(4), hi.y), true);
    text_at(dl, g_fonts.label, 12, ImVec2(lo.x + pad * 2 + icon_size, cy - t1.y / 2), faded(IM_COL32_WHITE, shown), text);
    dl->PopClipRect();
    g_u = saved_u;
}

// ===========================================================================================
// Online session (IE1): the online menu, the players, the chat
// ===========================================================================================

namespace {

// The online menu's settings page (Display, Sound, Controls, General).
Page g_online_page = Page::Game;
int g_online_focus_tab = 0;  // frames left to focus the chosen tab (opened: after ImGui's own first focus; LB / RB)
char g_chat_draft[kChatDraftBytes] = {};

// The players' own text without the characters the menu's fonts cannot draw (emoji...), which
// ImGui would show as a box.
std::string with_glyphs(const std::string& text, ImFont* font) {
    std::string out;
    out.reserve(text.size());
    const char* p = text.c_str();
    const char* end = p + text.size();
    while (p < end) {
        unsigned int c = 0;
        const char* start = p;
        const int n = ImTextCharFromUtf8(&c, p, end);
        if (n <= 0) break;
        p += n;
        // A character beyond 16 bits comes back as U+FFFD (IM_UNICODE_CODEPOINT_INVALID): dropped too.
        if (c < 0x80 || (c != IM_UNICODE_CODEPOINT_INVALID && c <= IM_UNICODE_CODEPOINT_MAX && font->IsGlyphInFont(ImWchar(c))))
            out.append(start, p);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

ImU32 tone_colour(int tone) { return tone == 0 ? rgba(95, 211, 95) : tone == 1 ? kYellow : rgba(255, 120, 110); }

// The ground of a list row that can be chosen (mouse, Enter, A): lit under the pointer or the
// focus. The caller draws the row over it and moves on.
bool row_button(const char* id, float width, float h) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + width, lo.y + h);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(width, h), kNavButton);
    if (ImGui::IsItemHovered() || ImGui::IsItemFocused()) dl->AddRectFilled(lo, hi, rgba(58, 208, 255, 0.10f), U(3));
    focus_ring(dl, lo, hi, 0);
    ImGui::SetCursorScreenPos(lo);
    return pressed;
}

// `text` cut with an ellipsis to fit `width`.
std::string fitted(ImFont* font, float css, std::string text, float width) {
    if (text_size(font, css, text.c_str()).x <= width) return text;
    while (!text.empty()) {
        while (!text.empty() && (uint8_t(text.back()) & 0xC0) == 0x80) text.pop_back();
        if (!text.empty()) text.pop_back();
        if (text_size(font, css, (text + "\xE2\x80\xA6").c_str()).x <= width) break;
    }
    return text + "\xE2\x80\xA6";
}

// A player's row: the nearness bar, the name, the club tag and the detail on the right.
bool player_row(ImDrawList* dl, const OnlinePlayerRow& p, float width, float font) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float h = U(font * 2.1f);
    const bool pressed = row_button(("##" + p.id).c_str(), width, h);
    const float cy = at.y + h / 2;
    const float bar_w = U(4);
    dl->AddRectFilled(ImVec2(at.x, at.y + U(4)), ImVec2(at.x + bar_w, at.y + h - U(4)), rgba(120, 190, 255, 0.15f));
    const float lit = (h - U(8)) * std::clamp(p.nearness, 0.0f, 1.0f);
    dl->AddRectFilled(ImVec2(at.x, at.y + h - U(4) - lit), ImVec2(at.x + bar_w, at.y + h - U(4)), accent());
    const ImVec2 ds = text_size(g_fonts.text, font * 0.85f, p.detail.c_str());
    text_at(dl, g_fonts.text, font * 0.85f, ImVec2(at.x + width - ds.x - U(8), cy - ds.y / 2), kMute, p.detail.c_str());
    float x = at.x + bar_w + U(10);
    const std::string club = p.club.empty() ? "" : "[" + p.club + "]";
    const float club_w = club.empty() ? 0 : text_size(g_fonts.heavy, font * 0.8f, club.c_str()).x + U(8);
    const std::string name = fitted(g_fonts.label, font, with_glyphs(p.name, g_fonts.label), at.x + width - ds.x - U(20) - club_w - x);
    const ImVec2 ns = text_size(g_fonts.label, font, name.c_str());
    text_at(dl, g_fonts.label, font, ImVec2(x, cy - ns.y / 2), kInk, name.c_str());
    x += ns.x + U(8);
    if (!club.empty()) {
        const ImVec2 cs = text_size(g_fonts.heavy, font * 0.8f, club.c_str());
        text_at(dl, g_fonts.heavy, font * 0.8f, ImVec2(x, cy - cs.y / 2), kYellow, club.c_str());
    }
    dl->AddLine(ImVec2(at.x, at.y + h - 0.5f), ImVec2(at.x + width, at.y + h - 0.5f), kLine, 1);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + h));
    ImGui::Dummy(ImVec2(width, 0));
    return pressed;
}

void players_page(const OnlinePanelData& data, OnlinePanelResult& out) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float width = ImGui::GetContentRegionAvail().x;
    section(data.players_title.c_str(), true);
    if (data.players.empty()) {
        note(L("Nobody else on this map and channel right now. Players who come here appear in the game and in this list."));
        return;
    }
    for (const OnlinePlayerRow& p : data.players) {
        if (player_row(dl, p, width, 15)) out = {OnlinePanelAction::OpenPlayer, p.id, false};
    }
}

// The requests to answer first, then the group, then the friends.
void friends_page(const OnlinePanelData& data, OnlinePanelResult& out) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float width = ImGui::GetContentRegionAvail().x;
    bool first = true;
    if (!data.requests.empty()) {
        section(L("WAITING FOR YOUR ANSWER"), first);
        first = false;
        for (const OnlineRequestRow& r : data.requests) {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const char *yes = L("Accept"), *no = L("Decline");
            const float yes_w = sk_width(yes, "check", SkSize::Sm), no_w = sk_width(no, nullptr, SkSize::Sm);
            const float h = U(40), room = width - yes_w - no_w - U(20);
            const std::string name = fitted(g_fonts.label, 15, with_glyphs(r.name, g_fonts.label), room);
            text_at(dl, g_fonts.label, 15, ImVec2(at.x + U(4), at.y + U(3)), kInk, name.c_str());
            text_at(dl, g_fonts.text, 12, ImVec2(at.x + U(4), at.y + U(21)), kMute, fitted(g_fonts.text, 12, r.detail, room).c_str());
            ImGui::PushID(r.id.c_str());
            ImGui::SetCursorScreenPos(ImVec2(at.x + width - yes_w - no_w - U(8), at.y + U(6)));
            if (sk(yes, "check", Tone::On, SkSize::Sm)) out = {OnlinePanelAction::Accept, r.id, r.group};
            ImGui::SetCursorScreenPos(ImVec2(at.x + width - no_w, at.y + U(6)));
            if (sk(no, nullptr, Tone::Glass, SkSize::Sm)) out = {OnlinePanelAction::Decline, r.id, r.group};
            ImGui::PopID();
            dl->AddLine(ImVec2(at.x, at.y + h - 0.5f), ImVec2(at.x + width, at.y + h - 0.5f), kLine, 1);
            ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + h));
            ImGui::Dummy(ImVec2(width, 0));
        }
    }
    if (!data.group.empty()) {
        section(data.group_title.c_str(), first);
        first = false;
        ImGui::PushID("group");
        for (const OnlinePlayerRow& p : data.group) {
            if (player_row(dl, p, width, 15)) out = {OnlinePanelAction::OpenPlayer, p.id, false};
        }
        ImGui::Dummy(ImVec2(1, U(6)));
        if (sk(L("Leave the group"), nullptr, Tone::Glass, SkSize::Sm)) out = {OnlinePanelAction::LeaveGroup, "", true};
        ImGui::PopID();
    }
    section(L("FRIENDS"), first);
    if (data.friends.empty()) {
        note(data.can_add ? L("No friend yet. Choose a player on the map or in the Players tab to add them; you can also add a friend by name in the launcher.")
                          : L("None of your friends is online right now. Adding friends and accepting requests is done in the launcher, in Multiplayer."));
        return;
    }
    for (const OnlineFriendRow& f : data.friends) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float h = U(32), cy = at.y + h / 2;
        if (row_button(("##friend" + f.id).c_str(), width, h)) out = {OnlinePanelAction::OpenPlayer, f.id, false};
        dl->AddCircleFilled(ImVec2(at.x + U(8), cy), U(4.5f), f.online ? rgba(95, 211, 95) : rgba(120, 140, 170, 0.6f));
        const ImVec2 ws = text_size(g_fonts.text, 12.5f, f.where.c_str());
        text_at(dl, g_fonts.text, 12.5f, ImVec2(at.x + width - ws.x - U(8), cy - ws.y / 2), kMute, f.where.c_str());
        const std::string name = fitted(g_fonts.label, 15, with_glyphs(f.name, g_fonts.label), width - ws.x - U(40));
        const ImVec2 ns = text_size(g_fonts.label, 15, name.c_str());
        text_at(dl, g_fonts.label, 15, ImVec2(at.x + U(22), cy - ns.y / 2), f.online ? kInk : kMute, name.c_str());
        dl->AddLine(ImVec2(at.x, at.y + h - 0.5f), ImVec2(at.x + width, at.y + h - 0.5f), kLine, 1);
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + h));
        ImGui::Dummy(ImVec2(width, 0));
    }
}

}  // namespace

OnlinePanelResult online_panel(Config& config, const std::string& path, const SettingsOptions& options,
                               const OnlinePanelData& data, OnlineTab& tab) {
    const OnlineAccent green;
    g_session.config = &config;
    g_session.path = path;
    g_session.options = options;
    g_session.options.online = true;
    OnlinePanelResult result;
    OnlinePanelAction& action = result.action;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 full = viewport->Size;
    // A window over the running game, not the whole screen: the game stays visible around it.
    const ImVec2 size(std::floor(std::min(full.x * 0.94f, std::max(full.x * 0.62f, full.y * 1.15f))),
                      std::floor(full.y * 0.86f));
    const ImVec2 origin(viewport->Pos.x + std::floor((full.x - size.x) / 2), viewport->Pos.y + std::floor((full.y - size.y) / 2));
    const float saved_u = g_u;
    g_u = std::clamp(std::min(size.x / 900, size.y / 640), 0.5f, 3.0f);
    ImGuiStyle& style = ImGui::GetStyle();
    const float saved_font = style.FontScaleMain, saved_scrollbar = style.ScrollbarSize, saved_rounding = style.ScrollbarRounding;
    style.FontScaleMain = 13 * 1.2f * g_u / (style.FontSizeBase * std::max(0.01f, style.FontScaleDpi));
    style.ScrollbarSize = U(10);
    style.ScrollbarRounding = U(5);

    ImGui::SetNextWindowPos(origin);
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("online_menu", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    backdrop(dl, origin, size);
    const bool appearing = ImGui::IsWindowAppearing();
    if (appearing) g_nav_ring = gamepad_used_last();
    if (appearing) g_online_focus_tab = 2;
    const bool popup_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);

    const float side = U(30), top = U(22), foot_h = U(40);
    float y = origin.y + top;
    // The title, then who is playing (name, channel, ping) on the right.
    {
        const char* title = L("Online");
        const ImVec2 ts = text_size(g_fonts.heavy, 30, title);
        text_at(dl, g_fonts.heavy, 30, ImVec2(origin.x + side, y - U(4)), kInk, title);
        // The close button (for the mouse and the touch screen; Escape and B / Circle do the same).
        const float close_w = sk_width("\xC3\x97", nullptr, SkSize::Sm);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + size.x - side - close_w, y));
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (sk("\xC3\x97", nullptr, Tone::Glass, SkSize::Sm, close_w, false, "##online_close")) action = OnlinePanelAction::Close;
        ImGui::PopItemFlag();
        const ImVec2 ms = text_size(g_fonts.label, 13, data.me.c_str());
        text_at(dl, g_fonts.label, 13, ImVec2(origin.x + size.x - side - close_w - U(14) - ms.x, y + U(15) - ms.y / 2), kMute,
                data.me.c_str());
        y += ts.y + U(4);
    }

    // The tabs. Gamepad LB / RB go from one to the next; B closes the menu (or a popup).
    struct TabEntry {
        OnlineTab tab;
        const char* label;
        const char* icon_name;
    };
    // Requests waiting: their number beside « Friends », on every page.
    const std::string friends_label =
        data.requests.empty() ? std::string(L("Friends")) : std::string(L("Friends")) + " (" + std::to_string(data.requests.size()) + ")";
    const TabEntry tabs[] = {{OnlineTab::Players, L("Players"), "globe"},
                             {OnlineTab::Friends, friends_label.c_str(), "check"},
                             {OnlineTab::Settings, L("Settings"), "sliders"},
                             {OnlineTab::Quit, L("Quit"), nullptr}};
    const int n_tabs = int(std::size(tabs));
    if (!g_pending.active && !popup_open) {
        int current = 0;
        for (int i = 0; i < n_tabs; i++) {
            if (tabs[i].tab == tab) current = i;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) {
            tab = tabs[(current + n_tabs - 1) % n_tabs].tab;
            g_online_focus_tab = 1;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) {
            tab = tabs[(current + 1) % n_tabs].tab;
            g_online_focus_tab = 1;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) action = OnlinePanelAction::Close;
        // A click on an empty part leaves nothing focused: the next arrow starts again from the tab.
        const ImGuiContext& ctx = *ImGui::GetCurrentContext();
        if (!appearing && g_online_focus_tab == 0 && (ctx.NavId == 0 || !ctx.NavCursorVisible) && !ctx.IO.WantTextInput) {
            for (const ImGuiKey k : {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadUp,
                                     ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight}) {
                if (ImGui::IsKeyPressed(k, false)) g_online_focus_tab = 1;
            }
        }
    }
    {
        float x = origin.x + side;
        for (int i = 0; i < n_tabs; i++) {
            const TabEntry& t = tabs[i];
            const bool on = t.tab == tab;
            const float w = std::max(U(110), sk_width(t.label, t.icon_name, SkSize::Md));
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            ImGui::PushID(i);
            if (sk(t.label, t.icon_name, on ? Tone::On : t.tab == OnlineTab::Quit ? Tone::Red : Tone::Glass, SkSize::Md, w, false,
                   "##tab")) {
                tab = t.tab;
            }
            if (on && g_online_focus_tab > 0) {
                g_online_focus_tab--;
                ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
                ImGui::SetNavCursorVisible(true);
            }
            ImGui::PopID();
            x += w + U(8);
        }
        y += U(36) + U(12);
    }

    // The page.
    const ImVec2 panel_lo(origin.x + side, y), panel_hi(origin.x + size.x - side, origin.y + size.y - foot_h - U(14));
    panel_back(dl, panel_lo, panel_hi);
    ImGui::SetCursorScreenPos(ImVec2(panel_lo.x, panel_lo.y + U(3)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(22), U(14)));
    ImGui::BeginChild("online_page", ImVec2(panel_hi.x - panel_lo.x, panel_hi.y - panel_lo.y - U(3)),
                      ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    switch (tab) {
        case OnlineTab::Settings: {
            const Page pages[] = {Page::Game, Page::Display, Page::Sound, Page::Controls, Page::Accessibility};
            const std::vector<std::string> names = {L("Game"), L("Display"), L("Sound"), L("Controls"), L("Accessibility")};
            int chosen = 0;
            for (int i = 0; i < 5; i++) {
                if (pages[i] == g_online_page) chosen = i;
            }
            const int pressed = seg("online_settings", names, chosen);
            if (pressed >= 0) {
                g_online_page = pages[pressed];
                g_pending.active = false;
            }
            ImGui::Dummy(ImVec2(1, U(6)));
            PauseAction ignored = PauseAction::None;
            g_panel.page = g_online_page;
            switch (g_online_page) {
                case Page::Display: display_page(ignored); break;
                case Page::Sound: sound_page(); break;
                case Page::Controls: controls_page(); break;
                case Page::Accessibility: accessibility_page(); break;
                default: game_page(); break;
            }
            break;
        }
        case OnlineTab::Players: players_page(data, result); break;
        case OnlineTab::Friends: friends_page(data, result); break;
        case OnlineTab::Quit: {
            section(L("QUIT THE GAME"), true);
            using Keeper = OnlinePanelData::Keeper;
            const Keeper keeper = data.keeper;
            note(keeper == Keeper::Server ? L("Your game is kept on the server as you play. Next time, you can go on from where you quit.")
                 : keeper == Keeper::ServerSoon
                     ? L("Your game is kept on the server once you can walk around. If you quit before that, the opening starts again.")
                     : L("Online, your progress is the game's own save: each time the game saves, it is sent to the server, and once more when you quit."));
            ImGui::Dummy(ImVec2(1, U(14)));
            if (sk(L("Quit the game"), nullptr, Tone::Red, SkSize::Md)) ImGui::OpenPopup("##online_quit_q");
            if (ask_dialog("##online_quit_q", L("Quit the game"),
                           keeper == Keeper::Server       ? L("Close the game? Next time, you can go on from this moment.")
                           : keeper == Keeper::ServerSoon ? L("Close the game? The opening will start again next time.")
                                                          : L("Close the game? Your last save is sent to the server; what you did since then is lost."),
                           L("Quit"), true)) {
                action = OnlinePanelAction::Quit;
            }
            break;
        }
    }
    ImGui::Dummy(ImVec2(1, U(12)));
    ImGui::EndChild();

    // The footer: the online save's state on the left, the shortcuts on the right.
    {
        const ImVec2 lo(origin.x, origin.y + size.y - foot_h), hi(origin.x + size.x, origin.y + size.y);
        dl->AddRectFilled(lo, hi, rgba(3, 7, 20, 0.72f), U(4), ImDrawFlags_RoundCornersBottom);
        dl->AddLine(lo, ImVec2(hi.x, lo.y), rgba(120, 190, 255, 0.18f), 1);
        const float cy = (lo.y + hi.y) / 2;
        float x = lo.x + side;
        if (!data.save_status.empty()) {
            const ImU32 col = tone_colour(data.save_tone);
            dl->AddCircleFilled(ImVec2(x + U(4), cy), U(4), col);
            x += U(14);
            const std::string line = data.save_title + " \xC2\xB7 " + data.save_status;
            const ImVec2 ts = text_size(g_fonts.text, 12, line.c_str());
            text_at(dl, g_fonts.text, 12, ImVec2(x, cy - ts.y / 2), kSkInk, line.c_str());
            x += ts.x + U(20);
        }
        const ImVec2 ks = text_size(g_fonts.label, 12, data.shortcuts.c_str());
        if (x + ks.x < hi.x - side) text_at(dl, g_fonts.label, 12, ImVec2(hi.x - side - ks.x, cy - ks.y / 2), kMute, data.shortcuts.c_str());
    }
    ImGui::End();
    style.FontScaleMain = saved_font;
    style.ScrollbarSize = saved_scrollbar;
    style.ScrollbarRounding = saved_rounding;
    g_u = saved_u;
    return result;
}

void online_players_overlay(const OnlinePanelData& data) {
    const OnlineAccent green;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const float pad = U(12), row_h = U(24);
    const size_t shown = std::min<size_t>(data.players.size(), 10);
    const float width = std::min(U(360), io.DisplaySize.x - pad * 2);
    const ImVec2 ts = text_size(g_fonts.heavy, 13, data.players_title.c_str());
    const char* empty = L("Nobody else here right now.");
    const float body_h = shown ? row_h * float(shown) + (data.players.size() > shown ? U(18) : 0) : text_size(g_fonts.text, 13, empty, width - pad * 2).y;
    const float height = pad + ts.y + U(8) + body_h + pad;
    const ImVec2 lo((io.DisplaySize.x - width) / 2, U(52));
    const ImVec2 hi(lo.x + width, lo.y + height);
    dl->AddRectFilledMultiColor(lo, hi, rgba(10, 24, 62, 0.94f), rgba(10, 24, 62, 0.94f), rgba(6, 14, 40, 0.96f), rgba(6, 14, 40, 0.96f));
    dl->AddRect(lo, hi, rgba(120, 190, 255, 0.28f));
    const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.62f, lo.y), ImVec2(lo.x + width * 0.62f - U(6), lo.y + U(3)), ImVec2(lo.x, lo.y + U(3))};
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(strip, 4, accent());
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, strip[1], accent(), accent_end());
    float y = lo.y + pad;
    text_at(dl, g_fonts.heavy, 13, ImVec2(lo.x + pad, y), kYellow, data.players_title.c_str());
    y += ts.y + U(8);
    dl->PushClipRect(lo, hi, true);
    if (!shown) text_at(dl, g_fonts.text, 13, ImVec2(lo.x + pad, y), kMute, empty, width - pad * 2);
    for (size_t i = 0; i < shown; i++) {
        const OnlinePlayerRow& p = data.players[i];
        const float cy = y + row_h / 2;
        const float lit = (row_h - U(8)) * std::clamp(p.nearness, 0.0f, 1.0f);
        dl->AddRectFilled(ImVec2(lo.x + pad, y + U(4)), ImVec2(lo.x + pad + U(3), y + row_h - U(4)), rgba(120, 190, 255, 0.15f));
        dl->AddRectFilled(ImVec2(lo.x + pad, y + row_h - U(4) - lit), ImVec2(lo.x + pad + U(3), y + row_h - U(4)), accent());
        std::string name = with_glyphs(p.name, g_fonts.label);
        if (!p.club.empty()) name += "  [" + p.club + "]";
        const ImVec2 ns = text_size(g_fonts.label, 14, name.c_str());
        text_at(dl, g_fonts.label, 14, ImVec2(lo.x + pad + U(12), cy - ns.y / 2), kInk, name.c_str());
        const ImVec2 ds = text_size(g_fonts.text, 12, p.detail.c_str());
        text_at(dl, g_fonts.text, 12, ImVec2(hi.x - pad - ds.x, cy - ds.y / 2), kMute, p.detail.c_str());
        y += row_h;
    }
    if (data.players.size() > shown) {
        char more[64];
        std::snprintf(more, sizeof more, L("and %d more"), int(data.players.size() - shown));
        text_at(dl, g_fonts.text, 12, ImVec2(lo.x + pad + U(12), y), kMute, more);
    }
    dl->PopClipRect();
    g_u = saved_u;
}

void online_chat_log(const std::vector<OnlineChatLine>& lines, int unread, const std::string& key, const OnlineChatArea& area) {
    const bool top = area.top;
    if (lines.empty() && unread <= 0) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const float margin = U(10), pad = U(6), font = 13;
    const float width = std::min(U(400), io.DisplaySize.x - margin * 2);
    const float wrap = width - pad * 2;
    float bottom = io.DisplaySize.y - margin, pill_h = 0;
    const float head = g_badge_left && g_badge_frame == ImGui::GetFrameCount() ? g_badge_foot + U(4) : std::max(margin, io.DisplaySize.y * area.from);
    if (unread > 0) {  // messages for this player: how many, and the key that opens the chat
        char text[96];
        std::snprintf(text, sizeof text, unread == 1 ? L("%d new message") : L("%d new messages"), unread);
        const ImVec2 ks = text_size(g_fonts.heavy, 11, key.c_str()), ts = text_size(g_fonts.label, 13, text);
        const float h = U(24);
        if (top) bottom = head + h;
        pill_h = h + U(4);
        const float key_w = key.empty() ? 0 : ks.x + U(12);
        const ImVec2 lo(margin, bottom - h), hi(margin + key_w + ts.x + U(18), bottom);
        dl->AddRectFilled(lo, hi, rgba(6, 14, 40, 0.88f), U(3));
        dl->AddRect(lo, hi, rgba(95, 211, 95, 0.7f), U(3));
        if (key_w > 0) {
            dl->AddRectFilled(ImVec2(lo.x + U(4), lo.y + U(4)), ImVec2(lo.x + U(4) + key_w - U(2), hi.y - U(4)), rgba(28, 124, 62), U(2));
            text_at(dl, g_fonts.heavy, 11, ImVec2(lo.x + U(9), (lo.y + hi.y - ks.y) / 2), IM_COL32_WHITE, key.c_str());
        }
        text_at(dl, g_fonts.label, 13, ImVec2(lo.x + key_w + U(10), (lo.y + hi.y - ts.y) / 2), kInk, text);
        bottom -= h + U(4);
    }
    // Measure from the newest line up, while it fits in about a third of the screen.
    const float max_h = io.DisplaySize.y * 0.36f;
    struct Laid {
        const OnlineChatLine* line;
        std::string tag, name;  // drawn first, in colour ("" for a line of the game itself)
        std::string text;
        float head_w;           // the message starts after them and wraps beside them
        float h, w;
    };
    std::vector<Laid> laid;
    float total = 0;
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        if (it->alpha <= 0.01f) continue;
        Laid l{&*it, "", "", "", 0, 0, 0};
        l.text = with_glyphs(it->text, g_fonts.text);
        if (!it->name.empty()) {
            l.tag = it->tag.empty() ? "" : it->tag + " ";
            l.name = with_glyphs(it->name, g_fonts.label) + ": ";
            l.head_w = text_size(g_fonts.text, font, l.tag.c_str()).x + text_size(g_fonts.label, font, l.name.c_str()).x;
            if (l.head_w > wrap * 0.6f) l.head_w = 0;  // a very long name: the message goes under it
        }
        const ImVec2 ms = text_size(g_fonts.text, font, l.text.c_str(), wrap - l.head_w);
        const float head_h = l.name.empty() || l.head_w > 0 ? 0 : text_size(g_fonts.label, font, l.name.c_str()).y;
        l.h = head_h + ms.y + U(2);
        l.w = std::min(wrap, l.head_w + ms.x);
        if (total + l.h > max_h) break;
        total += l.h;
        laid.push_back(std::move(l));
    }
    float y = top ? head + pill_h + total + U(2) : bottom - pad;
    corner_taken(top, y);
    for (const Laid& l : laid) {
        y -= l.h;
        const float a = std::clamp(l.line->alpha, 0.0f, 1.0f);
        // Each line on its own shadow so it reads over the game.
        dl->AddRectFilled(ImVec2(margin, y - U(1)), ImVec2(margin + l.w + pad * 2, y + l.h - U(1)), faded(rgba(6, 14, 40), 0.62f * a), U(2));
        float x = margin + pad, ty = y;
        if (l.line->name.empty()) {
            text_at(dl, g_fonts.text, font, ImVec2(x, ty), faded(kYellow, a), l.text.c_str(), wrap);
            continue;
        }
        if (!l.tag.empty()) {
            text_at(dl, g_fonts.text, font, ImVec2(x, ty), faded(kMute, a), l.tag.c_str());
            x += text_size(g_fonts.text, font, l.tag.c_str()).x;
        }
        text_at(dl, g_fonts.label, font, ImVec2(x, ty), faded(l.line->own ? kYellow : kCyan, a), l.name.c_str());
        if (l.head_w > 0) {
            x = margin + pad + l.head_w;
        } else {
            x = margin + pad;
            ty += text_size(g_fonts.label, font, l.name.c_str()).y;
        }
        text_at(dl, g_fonts.text, font, ImVec2(x, ty), faded(kInk, a), l.text.c_str(), wrap - l.head_w);
    }
    g_u = saved_u;
}

void online_chat_forget() { g_chat_draft[0] = 0; }

OnlineChatResult online_chat(const OnlineChatView& view, bool focus_now, bool keyboard) {
    const OnlineAccent green;
    const ImGuiIO& io = ImGui::GetIO();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    OnlineChatResult result;
    const float margin = U(10), pad = U(8), tab_h = U(24), input_h = U(28), font = 13;
    const float width = std::min(U(430), io.DisplaySize.x - margin * 2);
    const bool quick = !view.quick.empty();
    const float quick_h = quick ? U(18) * float(view.quick.size()) + pad : 0;
    const float head = view.area.top && g_badge_left && g_badge_frame >= ImGui::GetFrameCount() - 1 ? g_badge_foot + U(4) : 0;
    const float from = std::max({margin, io.DisplaySize.y * view.area.from, head});
    const float to = std::min(io.DisplaySize.y - margin, io.DisplaySize.y * view.area.to);
    const float height = std::min(U(250) + quick_h, to - from);
    const float at = view.area.top ? from : to - height;
    const ImVec2 lo(margin, at), hi(margin + width, at + height);
    corner_taken(view.area.top, hi.y);
    ImGuiStyle& style = ImGui::GetStyle();
    const float saved_font = style.FontScaleMain, saved_bar = style.ScrollbarSize;
    style.FontScaleMain = 13 * 1.2f * g_u / (style.FontSizeBase * std::max(0.01f, style.FontScaleDpi));
    style.ScrollbarSize = U(8);
    ImGui::SetNextWindowPos(lo);
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("online_chat", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(lo, hi, rgba(6, 14, 40, 0.86f), U(4));
    dl->AddRect(lo, hi, rgba(120, 190, 255, 0.28f), U(4));

    // The tabs: all of them on one line, narrower when a language needs more room.
    const int n = int(view.tabs.size());
    float need = 0;
    for (const OnlineChatTab& t : view.tabs) need += text_size(g_fonts.label, 12.5f, t.name.c_str()).x;
    float gap = U(16);
    for (const OnlineChatTab& t : view.tabs) need += t.unread > 0 ? U(17) : 0;
    gap = std::clamp((width - pad * 2 - need) / float(std::max(1, n)), U(4), U(18));
    const float tab_font = 12.5f * std::min(1.0f, (width - pad * 2 - gap * float(n)) / std::max(1.0f, need));
    float x = lo.x + pad;
    for (int i = 0; i < n; i++) {
        const OnlineChatTab& t = view.tabs[i];
        const ImVec2 ts = text_size(g_fonts.label, tab_font, t.name.c_str());
        const float w = ts.x + gap + (t.unread > 0 ? U(17) : 0);
        const ImVec2 a(x, lo.y + U(3)), b(x + w, lo.y + U(3) + tab_h);
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##tab", ImVec2(w, tab_h))) result.kind = OnlineChatResult::Kind::Tab, result.tab = i;
        const bool over = ImGui::IsItemHovered(), on = i == view.chosen;
        ImGui::PopID();
        const float cy = (a.y + b.y) / 2;
        text_at(dl, g_fonts.label, tab_font, ImVec2(x + gap / 2, cy - ts.y / 2), on ? IM_COL32_WHITE : over ? kInk : kMute, t.name.c_str());
        if (on) dl->AddRectFilled(ImVec2(a.x + U(2), b.y - U(3)), ImVec2(b.x - U(2), b.y), rgba(95, 211, 95), U(1));
        if (t.unread > 0) {
            const std::string count = t.unread > 9 ? "9+" : std::to_string(t.unread);
            const ImVec2 c(x + gap / 2 + ts.x + U(10), cy);
            const ImVec2 cs = text_size(g_fonts.heavy, 9.5f, count.c_str());
            dl->AddCircleFilled(c, U(7), rgba(28, 124, 62));
            text_at(dl, g_fonts.heavy, 9.5f, ImVec2(c.x - cs.x / 2, c.y - cs.y / 2), IM_COL32_WHITE, count.c_str());
        }
        x += w;
    }
    const float top = lo.y + U(3) + tab_h;
    dl->AddLine(ImVec2(lo.x, top), ImVec2(hi.x, top), kLine, 1);

    // The lines of this tab, the newest at the bottom.
    const float bottom = hi.y - input_h - U(6) - quick_h;
    ImGui::SetCursorScreenPos(ImVec2(lo.x + pad, top + U(4)));
    ImGui::BeginChild("lines", ImVec2(width - pad * 2, bottom - top - U(8)), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav);
    {
        static int last_tab = -1;
        static size_t last_count = 0;
        static std::string last_text;
        ImDrawList* cl = ImGui::GetWindowDrawList();
        const float wrap = ImGui::GetContentRegionAvail().x - U(10);
        if (view.lines.empty()) text_at(cl, g_fonts.text, font, ImGui::GetCursorScreenPos(), kMute, view.empty.c_str(), wrap);
        int id = 0;
        for (const OnlineChatLine& l : view.lines) {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const std::string text = with_glyphs(l.text, g_fonts.text);
            if (l.name.empty()) {
                const ImVec2 ms = text_size(g_fonts.text, font, text.c_str(), wrap);
                text_at(cl, g_fonts.text, font, at, kYellow, text.c_str(), wrap);
                ImGui::Dummy(ImVec2(wrap, ms.y + U(2)));
                continue;
            }
            const std::string name = with_glyphs(l.name, g_fonts.label) + ": ";
            const ImVec2 ns = text_size(g_fonts.label, font, name.c_str());
            const bool under = ns.x > wrap * 0.6f;  // a very long name: the message goes under it
            const float head = under ? 0 : ns.x;
            const ImVec2 ms = text_size(g_fonts.text, font, text.c_str(), wrap - head);
            bool over = false;
            ImGui::PushID(id++);
            if (!l.from_id.empty()) {
                if (ImGui::InvisibleButton("##who", ImVec2(std::min(ns.x, wrap), ns.y))) {
                    result.kind = OnlineChatResult::Kind::OpenPlayer;
                    result.text = l.from_id;
                }
                over = ImGui::IsItemHovered();
                if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            ImGui::PopID();
            text_at(cl, g_fonts.label, font, at, l.own ? kYellow : over ? IM_COL32_WHITE : kCyan, name.c_str());
            if (over) cl->AddLine(ImVec2(at.x, at.y + ns.y - U(1)), ImVec2(at.x + ns.x - U(7), at.y + ns.y - U(1)), kCyan, U(1));
            text_at(cl, g_fonts.text, font, ImVec2(at.x + head, at.y + (under ? ns.y : 0)), kInk, text.c_str(), wrap - head);
            ImGui::SetCursorScreenPos(at);
            ImGui::Dummy(ImVec2(wrap, (under ? ns.y : 0) + ms.y + U(2)));
        }
        const std::string newest = view.lines.empty() ? "" : view.lines.back().text;
        const bool fresh = view.chosen != last_tab || view.lines.size() != last_count || newest != last_text;
        if (focus_now || fresh) ImGui::SetScrollHereY(1.0f);
        last_tab = view.chosen;
        last_count = view.lines.size();
        last_text = newest;
    }
    ImGui::EndChild();

    // With a gamepad: ready sentences, for a player without a keyboard at hand.
    static int quick_at = 0;
    if (quick && view.can_write) {
        const int count = int(view.quick.size());
        quick_at = std::clamp(quick_at, 0, count - 1);
        dl->AddLine(ImVec2(lo.x, bottom), ImVec2(hi.x, bottom), kLine, 1);
        for (int i = 0; i < count; i++) {
            const ImVec2 a(lo.x + pad, bottom + U(4) + U(18) * float(i));
            if (i == quick_at) dl->AddRectFilled(ImVec2(a.x - U(3), a.y), ImVec2(hi.x - pad, a.y + U(18)), rgba(28, 124, 62, 0.75f), U(2));
            const ImVec2 ts = text_size(g_fonts.text, 12.5f, view.quick[i].c_str());
            text_at(dl, g_fonts.text, 12.5f, ImVec2(a.x + U(3), a.y + (U(18) - ts.y) / 2), i == quick_at ? IM_COL32_WHITE : kSkInk, view.quick[i].c_str());
        }
        if (keyboard) {
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown)) quick_at = (quick_at + 1) % count;
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp)) quick_at = (quick_at + count - 1) % count;
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) {
                result.kind = OnlineChatResult::Kind::Send;
                result.text = view.quick[quick_at];
            }
        }
    }

    // The line to write in, with who a private message goes to.
    const ImVec2 in_lo(lo.x + U(4), hi.y - input_h - U(4)), in_hi(hi.x - U(4), hi.y - U(4));
    dl->AddRectFilled(in_lo, in_hi, rgba(3, 7, 20, 0.85f), U(3));
    dl->AddRect(in_lo, in_hi, rgba(95, 211, 95, 0.55f), U(3));
    float x0 = in_lo.x + U(8);
    if (!view.to.empty()) {
        const std::string to = fitted(g_fonts.heavy, 11, view.to, width * 0.4f);
        const ImVec2 cs = text_size(g_fonts.heavy, 11, to.c_str());
        dl->AddRectFilled(ImVec2(in_lo.x + U(4), in_lo.y + U(4)), ImVec2(in_lo.x + cs.x + U(16), in_hi.y - U(4)), rgba(28, 124, 62), U(2));
        text_at(dl, g_fonts.heavy, 11, ImVec2(in_lo.x + U(10), (in_lo.y + in_hi.y - cs.y) / 2), IM_COL32_WHITE, to.c_str());
        x0 = in_lo.x + cs.x + U(22);
    }
    struct Keys {
        static int callback(ImGuiInputTextCallbackData* data) {
            if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) *static_cast<bool*>(data->UserData) = true;
            return 0;
        }
    };
    bool tab_pressed = false, entered = false;
    if (!view.can_write) {
        const ImVec2 hs = text_size(g_fonts.text, 12.5f, view.hint.c_str());
        text_at(dl, g_fonts.text, 12.5f, ImVec2(x0, (in_lo.y + in_hi.y - hs.y) / 2), kMute, view.hint.c_str());
        tab_pressed = keyboard && ImGui::IsKeyPressed(ImGuiKey_Tab, false);
    } else {
        ImGui::SetCursorScreenPos(ImVec2(x0, in_lo.y + (input_h - ImGui::GetFrameHeight()) / 2));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
        ImGui::SetNextItemWidth(in_hi.x - x0 - U(6));
        if (focus_now && keyboard) ImGui::SetKeyboardFocusHere();
        entered = ImGui::InputTextWithHint("##chat", view.hint.c_str(), g_chat_draft, sizeof g_chat_draft,
                                           ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCompletion,
                                           &Keys::callback, &tab_pressed);
        const bool active = ImGui::IsItemActive();
        ImGui::PopStyleColor(3);
        // A click elsewhere in the chat: the line keeps the keyboard.
        if (keyboard && !entered && !focus_now && !active && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) ImGui::SetKeyboardFocusHere(-1);
    }
    if (result.kind == OnlineChatResult::Kind::None && keyboard) {
        int step = tab_pressed ? (io.KeyShift ? -1 : 1) : 0;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) step = -1;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) step = 1;
        if (entered) {
            result.kind = OnlineChatResult::Kind::Send;
            result.text = g_chat_draft;
            g_chat_draft[0] = '\0';
        } else if (step && n > 0) {
            result.kind = OnlineChatResult::Kind::Tab;
            result.tab = (view.chosen + step + n) % n;
        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            result.kind = OnlineChatResult::Kind::Cancel;
        }
    }
    ImGui::End();
    style.FontScaleMain = saved_font;
    style.ScrollbarSize = saved_bar;
    g_u = saved_u;
    return result;
}

int online_card(const OnlineCard& card, bool opened) {
    const OnlineAccent green;
    const ImGuiIO& io = ImGui::GetIO();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    ImGuiStyle& style = ImGui::GetStyle();
    const float saved_font = style.FontScaleMain;
    style.FontScaleMain = 13 * 1.2f * g_u / (style.FontSizeBase * std::max(0.01f, style.FontScaleDpi));
    int pressed = kOnlineCardNone;
    const float width = std::min(U(300), io.DisplaySize.x * 0.94f), pad = U(16);
    const float text_h = card.text.empty() ? 0 : text_size(g_fonts.text, 13, card.text.c_str(), width - pad * 2).y + U(10);
    const float score_h = card.score.empty() ? 0 : U(58);
    const float height = U(58) + score_h + text_h + float(card.buttons.size()) * U(36) + pad * 0.7f;
    const ImVec2 lo(std::floor((io.DisplaySize.x - width) / 2), std::floor((io.DisplaySize.y - height) / 2)), hi(lo.x + width, lo.y + height);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (opened) ImGui::SetNextWindowFocus();
    ImGui::Begin("online_card", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, rgba(2, 5, 16, 0.35f));
    panel_back(dl, lo, hi);
    dl->AddRect(lo, hi, rgba(95, 211, 95, 0.55f), U(4));
    const char* cross = "\xC3\x97";
    const float close_w = sk_width(cross, nullptr, SkSize::Sm);
    const std::string club = card.club.empty() ? "" : "[" + card.club + "]";
    const float club_w = club.empty() ? 0 : text_size(g_fonts.heavy, 13, club.c_str()).x + U(8);
    const std::string name = fitted(g_fonts.heavy, 20, with_glyphs(card.name, g_fonts.heavy), width - pad * 2 - close_w - U(8) - club_w);
    const ImU32 title = card.score.empty() || card.result == 0 ? kInk : card.result > 0 ? rgba(120, 230, 120) : rgba(255, 140, 130);
    text_at(dl, g_fonts.heavy, 20, ImVec2(lo.x + pad, lo.y + U(10)), title, name.c_str());
    if (!club.empty()) {
        text_at(dl, g_fonts.heavy, 13, ImVec2(lo.x + pad + text_size(g_fonts.heavy, 20, name.c_str()).x + U(8), lo.y + U(16)), kYellow, club.c_str());
    }
    text_at(dl, g_fonts.text, 12.5f, ImVec2(lo.x + pad, lo.y + U(35)), kMute, fitted(g_fonts.text, 12.5f, card.where, width - pad * 2).c_str());
    float y = lo.y + U(58);
    if (!card.score.empty()) {
        dl->AddRectFilled(ImVec2(lo.x + pad, y), ImVec2(hi.x - pad, y + U(46)), rgba(4, 10, 30, 0.7f), U(3));
        const ImVec2 ss = text_size(g_fonts.heavy, 28, card.score.c_str());
        const float cx = (lo.x + hi.x) / 2, side = (width - pad * 2 - ss.x) / 2 - U(20);
        text_at(dl, g_fonts.heavy, 28, ImVec2(cx - ss.x / 2, y + (U(46) - ss.y) / 2), IM_COL32_WHITE, card.score.c_str());
        const std::string left = fitted(g_fonts.label, 13, with_glyphs(card.mine, g_fonts.label), side);
        const std::string right = fitted(g_fonts.label, 13, with_glyphs(card.theirs, g_fonts.label), side);
        const ImVec2 rs = text_size(g_fonts.label, 13, right.c_str());
        text_at(dl, g_fonts.label, 13, ImVec2(lo.x + pad + U(10), y + (U(46) - rs.y) / 2), rgba(120, 190, 255), left.c_str());
        text_at(dl, g_fonts.label, 13, ImVec2(hi.x - pad - U(10) - rs.x, y + (U(46) - rs.y) / 2), kSkInk, right.c_str());
        y += score_h;
    }
    if (!card.text.empty()) {
        text_at(dl, g_fonts.text, 13, ImVec2(lo.x + pad, y), kSkInk, card.text.c_str(), width - pad * 2);
        y += text_h;
    }
    for (size_t i = 0; i < card.buttons.size(); i++) {
        const OnlineCardButton& b = card.buttons[i];
        ImGui::PushID(int(i));
        ImGui::SetCursorScreenPos(ImVec2(lo.x + pad, y));
        if (opened && i == 0) {
            g_nav_ring = gamepad_used_last();
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
        }
        if (sk(b.label.c_str(), b.icon, b.danger ? Tone::Red : Tone::Glass, SkSize::Md, width - pad * 2, true, "##do")) pressed = b.action;
        ImGui::PopID();
        y += U(36);
    }
    ImGui::SetCursorScreenPos(ImVec2(hi.x - pad * 0.6f - close_w, lo.y + U(8)));
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    if (sk(cross, nullptr, Tone::Glass, SkSize::Sm, close_w, false, "##card_close")) pressed = kOnlineCardClose;
    ImGui::PopItemFlag();
    if (!opened && pressed == kOnlineCardNone) {
        const bool outside = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsMouseHoveringRect(lo, hi, false);
        if (outside || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) pressed = kOnlineCardClose;
    }
    ImGui::End();
    style.FontScaleMain = saved_font;
    g_u = saved_u;
    return pressed;
}

void online_request_card(const OnlineRequestRow& row, const std::string& key_hint, float shown, float hit[8]) {
    for (int i = 0; i < 8; i++) hit[i] = 0;
    if (shown <= 0) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const float pad = U(12), width = std::min(U(330), io.DisplaySize.x * 0.94f), h = U(96);
    const float room = width - pad * 2;
    const ImVec2 lo(std::floor((io.DisplaySize.x - width) / 2), U(10) - (1 - shown) * (h + U(12))), hi(lo.x + width, lo.y + h);
    dl->AddRectFilledMultiColor(lo, hi, rgba(10, 24, 62, 0.95f), rgba(10, 24, 62, 0.95f), rgba(6, 14, 40, 0.97f), rgba(6, 14, 40, 0.97f));
    dl->AddRect(lo, hi, rgba(95, 211, 95, 0.6f));
    text_at(dl, g_fonts.heavy, 16, ImVec2(lo.x + pad, lo.y + U(8)), kInk, fitted(g_fonts.heavy, 16, with_glyphs(row.name, g_fonts.heavy), room).c_str());
    text_at(dl, g_fonts.text, 13, ImVec2(lo.x + pad, lo.y + U(29)), kSkInk, fitted(g_fonts.text, 13, row.detail, room).c_str());
    if (row.left >= 0) {
        dl->AddRectFilled(ImVec2(lo.x, hi.y - U(3)), ImVec2(lo.x + width * std::min(row.left, 1.0f), hi.y), rgba(95, 211, 95));
    }
    const char* labels[2] = {L("Accept"), L("Decline")};
    float x = lo.x + pad;
    const float y = lo.y + U(54), bh = U(28);
    for (int i = 0; i < 2; i++) {
        const ImVec2 ts = text_size(g_fonts.label, 13, labels[i]);
        const float w = ts.x + U(28);
        const ImVec2 a(x, y), b(x + w, y + bh);
        const bool over = ImGui::IsMouseHoveringRect(a, b, false);
        dl->AddRectFilled(a, b, i == 0 ? rgba(28, 124, 62) : rgba(16, 34, 80), U(3));
        dl->AddRect(a, b, over ? IM_COL32_WHITE : i == 0 ? rgba(95, 211, 95) : rgba(120, 190, 255, 0.4f), U(3));
        text_at(dl, g_fonts.label, 13, ImVec2(a.x + U(14), (a.y + b.y - ts.y) / 2), IM_COL32_WHITE, labels[i]);
        const float k = 1 / g_overlay_scale;
        hit[i * 4] = a.x * k, hit[i * 4 + 1] = a.y * k, hit[i * 4 + 2] = w * k, hit[i * 4 + 3] = bh * k;
        x += w + U(8);
    }
    const std::string key = fitted(g_fonts.text, 11.5f, key_hint, hi.x - pad - x);
    const ImVec2 ks = text_size(g_fonts.text, 11.5f, key.c_str());
    text_at(dl, g_fonts.text, 11.5f, ImVec2(hi.x - pad - ks.x, y + (bh - ks.y) / 2), kMute, key.c_str());
    g_u = saved_u;
}

void online_toast(const char* text, int tone, float shown) {
    if (shown <= 0 || !text || !*text) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const float pad = U(12), wrap = std::min(U(420), io.DisplaySize.x * 0.9f - pad * 2);
    const ImVec2 ts = text_size(g_fonts.label, 14, text, wrap);
    const float w = ts.x + pad * 2, h = ts.y + U(12);
    const ImVec2 lo(std::floor((io.DisplaySize.x - w) / 2), U(10) - (1 - shown) * (h + U(12))), hi(lo.x + w, lo.y + h);
    dl->AddRectFilled(lo, hi, rgba(6, 14, 40, 0.94f), U(3));
    dl->AddRect(lo, hi, faded(tone_colour(tone), 0.7f), U(3));
    text_at(dl, g_fonts.label, 14, ImVec2(lo.x + pad, lo.y + U(6)), IM_COL32_WHITE, text, wrap);
    g_u = saved_u;
}

void online_name_tag(const char* name, float x, float head_y, float unit, bool friendly) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float saved_u = g_u;
    // The size follows the picture, within what stays readable on a small and a large window.
    g_u = std::clamp(unit * g_overlay_scale * 0.42f, 0.85f, 2.4f);
    const std::string text = with_glyphs(name, g_fonts.label);
    const ImVec2 ts = text_size(g_fonts.label, 13, text.c_str());
    const float cx = x * g_overlay_scale, bottom = head_y * g_overlay_scale - U(3);
    const ImVec2 lo(std::floor(cx - ts.x / 2 - U(6)), std::floor(bottom - ts.y - U(4))), hi(cx + ts.x / 2 + U(6), bottom);
    dl->AddRectFilled(lo, hi, rgba(6, 14, 40, 0.72f), U(3));
    if (friendly) dl->AddRectFilled(ImVec2(lo.x, hi.y - U(2)), hi, rgba(95, 211, 95), U(1));
    text_at(dl, g_fonts.label, 13, ImVec2(cx - ts.x / 2, lo.y + U(2)), friendly ? rgba(190, 255, 190) : IM_COL32_WHITE, text.c_str());
    g_u = saved_u;
}

void release_inputs() {
    if (ImGui::GetCurrentContext()) ImGui::GetIO().ClearInputKeys();
}

// ===========================================================================================
// Touch controls (phone layout)
// ===========================================================================================

// Drawn like the pause menu's Controls page and the launcher's glyphs (Glyph.tsx): navy glass
// bodies with a light blue edge, A B X Y in their colours, the shoulders and Start / Select
// slanted like the launcher's .sk, the held ones lit (blue, or the button's colour). Every
// shape has a soft shadow so it reads over any picture; touch.opacity fades the whole.
namespace {

struct TouchInk {
    float a = 1;     // touch.opacity
    float u = 1;     // the controls' unit
    float edge = 1;  // width of the light edge
    bool contrast = false;
    ImU32 col(ImU32 c, float k = 1) const { return faded(c, a * k); }
};

constexpr ImU32 kContrastBody = rgba(touch::ContrastInk::body, touch::ContrastInk::body, touch::ContrastInk::body);
constexpr ImU32 kContrastInk = rgba(touch::ContrastInk::ink, touch::ContrastInk::ink, touch::ContrastInk::ink);
constexpr ImU32 kGlassTop = rgba(26, 46, 98), kGlassBottom = rgba(6, 14, 40);
constexpr ImU32 kGlassEdge = rgba(150, 205, 255);
// The launcher's face button colours (kXboxColours) by letter: A green, B red, X blue, Y yellow.
constexpr ImU32 kFaceColours[] = {rgba(95, 211, 95), rgba(255, 90, 90), rgba(79, 163, 255), rgba(255, 204, 51)};

ImU32 mix(ImU32 x, ImU32 y, float t) {
    const ImVec4 a = ImGui::ColorConvertU32ToFloat4(x), b = ImGui::ColorConvertU32ToFloat4(y);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                                                 a.w + (b.w - a.w) * t));
}

// Fills the draw list's current path, shading from `top` to `bottom` (vertically).
void fill_path(ImDrawList* dl, ImU32 top, ImU32 bottom, float y0, float y1, bool convex = true) {
    const int first = dl->VtxBuffer.Size;
    if (convex) dl->PathFillConvex(top);
    else dl->PathFillConcave(top);
    if (bottom != top) {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, ImVec2(0, y0), ImVec2(0, y1), top, bottom);
    }
}

// A round body: shadow, glass (or `lit`) and its edge.
void touch_disc(ImDrawList* dl, const TouchInk& k, ImVec2 c, float r, ImU32 edge, bool held, ImU32 lit_top = 0,
                ImU32 lit_bottom = 0, ImU32 tint = 0) {
    const int segments = std::clamp(int(r / 1.5f), 24, 96);
    if (k.contrast) {
        const float width = touch::ContrastInk::edge_width(r, k.edge, held);
        dl->AddCircleFilled(c, r, k.col(kContrastBody), segments);
        dl->AddCircle(c, r - width / 2, k.col(kContrastInk), segments, width);
        return;
    }
    dl->AddCircleFilled(ImVec2(c.x, c.y + k.u * 0.06f), r + k.u * 0.02f, k.col(rgba(0, 0, 0), 0.35f), segments);
    dl->PathClear();
    dl->PathArcTo(c, r, 0, 2 * IM_PI, segments);
    if (held) fill_path(dl, k.col(lit_top, 0.95f), k.col(lit_bottom, 0.95f), c.y - r, c.y + r);
    else fill_path(dl, k.col(tint ? mix(kGlassTop, tint, 0.22f) : kGlassTop, 0.82f), k.col(kGlassBottom, 0.82f), c.y - r, c.y + r);
    // A faint highlight on the upper half, as on the launcher's glass.
    dl->PathClear();
    dl->PathArcTo(c, r - k.edge * 1.5f, IM_PI * 1.15f, IM_PI * 1.85f, segments / 2);
    dl->PathStroke(k.col(IM_COL32_WHITE, held ? 0.35f : 0.16f), 0, k.edge);
    dl->AddCircle(c, r - k.edge / 2, k.col(edge, held ? 0.95f : 0.6f), segments, k.edge);
}

// A slanted body (the launcher's .sk): shadow, glass or the blue of a chosen one, its edge.
void touch_slab(ImDrawList* dl, const TouchInk& k, ImVec2 c, float rx, float ry, bool held) {
    const ImVec2 lo(c.x - rx, c.y - ry), hi(c.x + rx, c.y + ry);
    const float r = ry * 0.45f;
    if (k.contrast) {
        const float width = touch::ContrastInk::edge_width(ry, k.edge, held);
        slanted_path(dl, lo, hi, kSkew, -1, r, ImDrawFlags_RoundCornersAll);
        dl->PathFillConvex(k.col(kContrastBody));
        outline(dl, ImVec2(lo.x + width / 2, lo.y + width / 2), ImVec2(hi.x - width / 2, hi.y - width / 2),
                kSkew, k.col(kContrastInk), width, -1, r);
        return;
    }
    fill(dl, ImVec2(lo.x, lo.y + k.u * 0.06f), ImVec2(hi.x, hi.y + k.u * 0.06f), kSkew, k.col(rgba(0, 0, 0), 0.35f),
         k.col(rgba(0, 0, 0), 0.35f), -1, r);
    slanted_path(dl, lo, hi, kSkew, -1, r, ImDrawFlags_RoundCornersAll);
    const int first = dl->VtxBuffer.Size;
    if (held) {
        dl->PathFillConvex(k.col(kOnLeft, 0.95f));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(hi.x, lo.y), k.col(kOnLeft, 0.95f),
                                                      k.col(kOnRight, 0.95f));
    } else {
        fill_path(dl, k.col(kGlassTop, 0.82f), k.col(kGlassBottom, 0.82f), lo.y, hi.y);
    }
    outline(dl, ImVec2(lo.x + k.edge / 2, lo.y + k.edge / 2), ImVec2(hi.x - k.edge / 2, hi.y - k.edge / 2), kSkew,
            k.col(held ? kOnEdge : kGlassEdge, held ? 0.95f : 0.6f), k.edge, -1, r);
    if (held) {  // the yellow notch of a chosen .sk, on its lower left
        const float w = rx * 0.45f, h = std::max(k.edge * 1.6f, ry * 0.16f);
        fill(dl, ImVec2(lo.x + ry * 0.55f, hi.y - h - k.edge), ImVec2(lo.x + ry * 0.55f + w, hi.y - k.edge), kSkew,
             k.col(kYellow), k.col(kYellow), hi.y - ry);
    }
}

// The box of the ink of `text` (ASCII) drawn at (0, 0) with `font` at `px` pixels: from the
// glyphs' own boxes, not from the line (Kanit's line has more room above the capitals than
// below them, and an italic letter's advance is not where its ink is).
ImVec4 text_ink(ImFont* font, float px, const char* text) {
    ImFontBaked* baked = font->GetFontBaked(px);
    const float scale = px / baked->Size;
    float x = 0, x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
    for (const char* p = text; *p; p++) {
        const ImFontGlyph* g = baked->FindGlyph(ImWchar(static_cast<unsigned char>(*p)));
        if (!g) continue;
        if (g->Visible) {
            x0 = std::min(x0, x + g->X0 * scale);
            x1 = std::max(x1, x + g->X1 * scale);
            y0 = std::min(y0, g->Y0 * scale);
            y1 = std::max(y1, g->Y1 * scale);
        }
        x += g->AdvanceX * scale;
    }
    if (x0 > x1) return ImVec4(0, 0, 0, 0);
    return ImVec4(x0, y0, x1, y1);
}

// Text whose ink is centred on c, `px` pixels high (the font's line).
void touch_text(ImDrawList* dl, ImFont* font, float px, ImVec2 c, ImU32 col, const char* text) {
    const ImVec4 ink = text_ink(font, px, text);
    // AddText snaps the position to whole pixels: so does this.
    const ImVec2 at(std::floor(c.x - (ink.x + ink.z) / 2 + 0.5f), std::floor(c.y - (ink.y + ink.w) / 2 + 0.5f));
    dl->AddText(font, px, at, col, text);
}

// What a button does on this screen (touch_words.h): as large as `w` x `h` around c can have it, on three lines at most.
void touch_word(ImDrawList* dl, const TouchInk& k, ImVec2 c, float w, float h, ImU32 col, const char* english) {
    constexpr float kLine = 0.78f;  // of the font's line, which has room above and below the letters
    ImFont* const font = g_fonts.label;
    const char* const word = L(english);
    for (float px = std::floor(h / kLine);; px -= 1) {
        const auto width = [&](const char* a, const char* b) { return font->CalcTextSizeA(px, FLT_MAX, 0, a, b).x; };
        const std::string lines = text_lines::wrapped(word, w, width);
        float widest = 0;
        int count = 0;
        // A word is not cut, except in a language that has no spaces.
        for (const char *a = word, *b = a; static_cast<unsigned char>(*word) < 0xE0 && *a; a = *b ? b + 1 : b) {
            b = a + std::strcspn(a, " ");
            widest = std::max(widest, width(a, b));
        }
        each_line(lines, [&](const char* a, const char* b) { widest = std::max(widest, width(a, b)), count++; });
        if (px > 7 && (widest > w || count > 3 || float(count) * kLine * px > h)) continue;
        float y = c.y - float(count) * kLine * px / 2 - (1 - kLine) * px / 2;
        each_line(lines, [&](const char* a, const char* b) {
            const ImVec2 at(std::floor(c.x - width(a, b) / 2 + 0.5f), std::floor(y + 0.5f));
            if (!k.contrast) dl->AddText(font, px, ImVec2(at.x, at.y + std::max(1.0f, px * 0.06f)), faded(rgba(0, 0, 0), 0.6f * ImGui::ColorConvertU32ToFloat4(col).w), a, b);
            dl->AddText(font, px, at, col, a, b);
            y += kLine * px;
        });
        return;
    }
}

// The D-pad: a rounded cross of glass on a faint round plate, an arrow on each arm; an arm
// held looks pushed in and its arrow lights up (two arms for a diagonal).
void touch_dpad(ImDrawList* dl, const TouchInk& k, const TouchButton& b) {
    const ImVec2 c(b.cx, b.cy);
    const float len = b.rx * 0.94f, half = b.rx * 0.33f, round = half * 0.35f;
    if (!k.contrast) {
        dl->AddCircleFilled(c, b.rx * 1.06f, k.col(rgba(6, 16, 44), 0.32f), 64);
        dl->AddCircle(c, b.rx * 1.06f, k.col(kGlassEdge, 0.14f), 64, k.edge);
    }
    // The outline of the cross, clockwise from the top arm's left corner, its outer corners rounded.
    auto cross = [&](float dy, float shrink) {
        dl->PathClear();
        const float L = len - shrink, H = half - shrink, R = std::max(0.0f, round - shrink * 0.5f);
        auto p = [&](float x, float y) { return ImVec2(c.x + x, c.y + y + dy); };
        auto corner = [&](float x, float y, float a0) { dl->PathArcTo(p(x, y), R, a0, a0 + IM_PI / 2, 6); };
        corner(-H + R, -L + R, IM_PI);          // top arm
        corner(H - R, -L + R, IM_PI * 1.5f);
        dl->PathLineTo(p(H, -H));
        corner(L - R, -H + R, IM_PI * 1.5f);    // right arm
        corner(L - R, H - R, 0);
        dl->PathLineTo(p(H, H));
        corner(H - R, L - R, 0);                // bottom arm
        corner(-H + R, L - R, IM_PI * 0.5f);
        dl->PathLineTo(p(-H, H));
        corner(-L + R, H - R, IM_PI * 0.5f);    // left arm
        corner(-L + R, -H + R, IM_PI);
        dl->PathLineTo(p(-H, -H));
    };
    const struct {
        uint32_t bit, opposite;
        float dx, dy;
    } arms[] = {{kTouchUp, kTouchDown, 0, -1}, {kTouchDown, kTouchUp, 0, 1}, {kTouchLeft, kTouchRight, -1, 0}, {kTouchRight, kTouchLeft, 1, 0}};
    if (k.contrast) {
        // Same rounded cross and arrows, no colour or glow needed. An active
        // direction has a white ring around its arrow; diagonals show two.
        const float width = std::min(half * .20f, k.edge * touch::ContrastInk::edge_scale(false));
        cross(0, 0);
        dl->PathFillConcave(k.col(kContrastBody));
        cross(0, width / 2);
        dl->PathStroke(k.col(kContrastInk), ImDrawFlags_Closed, width);
        const float tip = len * .82f, base = len * .56f, wing = half * .42f;
        for (const auto& arm : arms) {
            const ImVec2 t(c.x + arm.dx * tip, c.y + arm.dy * tip);
            const ImVec2 m(c.x + arm.dx * base, c.y + arm.dy * base);
            const ImVec2 w(arm.dy * wing, arm.dx * wing);
            if (b.ways & arm.bit) {
                const ImVec2 mid((t.x + m.x) / 2, (t.y + m.y) / 2);
                dl->AddCircle(mid, wing * touch::ContrastInk::direction_mark, k.col(kContrastInk), 24, width);
            }
            dl->AddTriangleFilled(t, ImVec2(m.x + w.x,m.y + w.y), ImVec2(m.x - w.x,m.y - w.y), k.col(kContrastInk));
        }
        return;
    }
    cross(k.u * 0.06f, -k.u * 0.02f);
    dl->PathFillConcave(k.col(rgba(0, 0, 0), 0.35f));
    cross(0, 0);
    fill_path(dl, k.col(kGlassTop, 0.85f), k.col(kGlassBottom, 0.85f), c.y - len, c.y + len, false);
    // The arms held look pushed in, as if the cross tilted under the thumb: the arm darker,
    // deepest at its end, with a shadow inside its end and a light edge where it leaves the
    // middle; the arm across from it a little raised (lighter). Only the arrow lights up.
    const float inset = k.edge * 1.5f;
    const float near = half - inset, far = len - inset;  // the middle square stays as it is
    auto arm_box = [&](float dx, float dy, float from, float to, ImVec2& lo, ImVec2& hi) {
        if (dx != 0) {
            lo = ImVec2(dx > 0 ? c.x + from : c.x - to, c.y - half + inset);
            hi = ImVec2(dx > 0 ? c.x + to : c.x - from, c.y + half - inset);
        } else {
            lo = ImVec2(c.x - half + inset, dy > 0 ? c.y + from : c.y - to);
            hi = ImVec2(c.x + half - inset, dy > 0 ? c.y + to : c.y - from);
        }
    };
    auto ends = [](float dx, float dy) {
        return dx > 0 ? ImDrawFlags_RoundCornersRight : dx < 0 ? ImDrawFlags_RoundCornersLeft
               : dy > 0 ? ImDrawFlags_RoundCornersBottom : ImDrawFlags_RoundCornersTop;
    };
    for (const auto& arm : arms) {
        ImVec2 lo, hi;
        if (b.ways & arm.bit) {
            arm_box(arm.dx, arm.dy, near, far, lo, hi);
            dl->AddRectFilled(lo, hi, k.col(rgba(0, 0, 0), 0.4f), round * 0.7f, ends(arm.dx, arm.dy));
            const float t = std::max(k.edge * 1.6f, half * 0.12f);
            if (arm.dx != 0) {  // lit from above: the sunken arm's upper side in shadow
                dl->AddRectFilled(lo, ImVec2(hi.x, lo.y + t), k.col(rgba(0, 0, 0), 0.3f));
            }
            arm_box(arm.dx, arm.dy, near + (far - near) * 0.45f, far, lo, hi);  // deeper at the end
            dl->AddRectFilled(lo, hi, k.col(rgba(0, 0, 0), 0.25f), round * 0.7f, ends(arm.dx, arm.dy));
            // The shadow inside the end, the light edge by the middle.
            arm_box(arm.dx, arm.dy, far - t, far, lo, hi);
            dl->AddRectFilled(lo, hi, k.col(rgba(0, 0, 0), 0.35f), round * 0.7f, ends(arm.dx, arm.dy));
            arm_box(arm.dx, arm.dy, near, near + k.edge, lo, hi);
            dl->AddRectFilled(lo, hi, k.col(IM_COL32_WHITE, 0.16f));
        } else if ((b.ways & arm.opposite) && !(b.ways & (arm.dx != 0 ? kTouchUp | kTouchDown : kTouchLeft | kTouchRight))) {
            arm_box(arm.dx, arm.dy, near, far, lo, hi);
            dl->AddRectFilled(lo, hi, k.col(IM_COL32_WHITE, 0.06f), round * 0.7f, ends(arm.dx, arm.dy));
        }
    }
    cross(0, k.edge / 2);
    dl->PathStroke(k.col(kGlassEdge, 0.6f), ImDrawFlags_Closed, k.edge);
    // A shallow dimple in the middle, an arrow on each arm; a held arm's arrow, pushed in with
    // its arm, lights up in the launcher's cyan with a soft glow.
    dl->AddCircleFilled(c, half * 0.55f, k.col(rgba(0, 0, 0), 0.22f), 32);
    dl->AddCircle(c, half * 0.55f, k.col(IM_COL32_WHITE, 0.08f), 32, k.edge * 0.8f);
    const float tip = len * 0.82f, base = len * 0.56f, wing = half * 0.42f;
    for (const auto& arm : arms) {
        const bool lit = (b.ways & arm.bit) != 0;
        const float push = lit ? k.u * 0.035f : 0;  // the arm went down and out a little
        const ImVec2 t(c.x + arm.dx * (tip + push), c.y + arm.dy * (tip + push) + push * 0.5f);
        const ImVec2 m(c.x + arm.dx * (base + push), c.y + arm.dy * (base + push) + push * 0.5f);
        const ImVec2 w(arm.dy * wing, arm.dx * wing);  // across the arm
        if (lit) {
            const ImVec2 mid((t.x + m.x) / 2, (t.y + m.y) / 2);
            for (int i = 0; i < 5; i++) dl->AddCircleFilled(mid, wing * (2.1f - 0.25f * float(i)), k.col(kCyan, 0.05f), 32);
        }
        const ImU32 ink = lit ? k.col(mix(kCyan, IM_COL32_WHITE, 0.35f)) : k.col(kSkInk, 0.8f);
        dl->AddTriangleFilled(t, ImVec2(m.x + w.x, m.y + w.y), ImVec2(m.x - w.x, m.y - w.y), ink);
    }
}

// An eye (the button that hides the controls, crossed out; the handle that shows them, open).
void touch_eye(ImDrawList* dl, ImVec2 c, float s, ImU32 ink, float line, bool crossed) {
    const float w = s * 1.05f, h = s * 0.62f;
    dl->PathClear();
    dl->PathLineTo(ImVec2(c.x - w, c.y));
    dl->PathBezierQuadraticCurveTo(ImVec2(c.x, c.y - h * 1.6f), ImVec2(c.x + w, c.y), 12);
    dl->PathBezierQuadraticCurveTo(ImVec2(c.x, c.y + h * 1.6f), ImVec2(c.x - w, c.y), 12);
    dl->PathStroke(ink, ImDrawFlags_Closed, line);
    dl->AddCircleFilled(c, s * 0.3f, ink, 20);
    if (crossed) dl->AddLine(ImVec2(c.x - w * 0.85f, c.y + s * 0.85f), ImVec2(c.x + w * 0.85f, c.y - s * 0.85f), ink, line * 1.2f);
}

// The small round buttons' icons: the pause menu (three slanted bars), the other arrangement
// of the screens, fast forward (two arrows), hide (an eye crossed out) and the handle (an eye).
void touch_icon(ImDrawList* dl, const TouchInk& k, const TouchButton& b, bool to_stacked) {
    const ImVec2 c(b.cx, b.cy);
    const float s = b.rx * 0.42f;
    const ImU32 ink = k.contrast ? k.col(kContrastInk) : k.col(b.held ? IM_COL32_WHITE : kSkInk, 0.95f);
    switch (b.kind) {
        case TouchKind::Menu:
            for (int i = -1; i <= 1; i++) {
                const float y = c.y + float(i) * s * 0.62f, h = std::max(k.edge * 1.3f, s * 0.2f);
                fill(dl, ImVec2(c.x - s, y - h / 2), ImVec2(c.x + s, y + h / 2), kIconSkew, ink, ink, -1, h / 2);
            }
            break;
        case TouchKind::Layout: {
            // Two screens, stacked or side by side: the arrangement the button switches to.
            const float w = s * (to_stacked ? 1.15f : 0.9f), h = w * 0.75f, gap = s * 0.18f;
            for (int i = 0; i < 2; i++) {
                const float sign = i == 0 ? -1.0f : 1.0f;
                const ImVec2 mid = to_stacked ? ImVec2(c.x, c.y + sign * (h / 2 + gap / 2)) : ImVec2(c.x + sign * (w / 2 + gap / 2), c.y);
                const ImVec2 lo(mid.x - w / 2, mid.y - h / 2), hi(mid.x + w / 2, mid.y + h / 2);
                dl->AddRectFilled(lo, hi, faded(ink, 0.25f), s * 0.08f);
                dl->AddRect(lo, hi, ink, s * 0.08f, 0, std::max(k.edge, s * 0.12f));
            }
            break;
        }
        case TouchKind::Rewind:
            for (int i = 0; i < 2; i++) {
                const float x = c.x + s * 0.95f - float(i) * s * 0.95f;
                dl->AddTriangleFilled(ImVec2(x, c.y - s * 0.72f), ImVec2(x - s * 0.95f, c.y), ImVec2(x, c.y + s * 0.72f), ink);
            }
            break;
        case TouchKind::Turbo:
            touch_text(dl, g_fonts.heavy, b.rx * 1.08f, c, ink, b.label);
            break;
        case TouchKind::FastForward:
            for (int i = 0; i < 2; i++) {
                const float x = c.x - s * 0.95f + float(i) * s * 0.95f;
                dl->AddTriangleFilled(ImVec2(x, c.y - s * 0.72f), ImVec2(x + s * 0.95f, c.y), ImVec2(x, c.y + s * 0.72f), ink);
            }
            break;
        case TouchKind::Hide:
        case TouchKind::Show:
            touch_eye(dl, c, s, ink, std::max(k.edge, s * 0.16f), b.kind == TouchKind::Hide);
            break;
        default:
            break;
    }
}

}  // namespace

void touch_controls(const std::vector<TouchButton>& buttons, float unit, float opacity, bool to_stacked) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    TouchInk k;
    k.a = std::clamp(opacity, 0.05f, 1.0f);
    k.u = std::max(unit, 1.0f);
    k.edge = std::max(1.5f, k.u * 0.03f);
    k.contrast = g_high_contrast;  // read_accessibility_settings, same as the menu
    // The face buttons share a faint round plate, like the D-pad's.
    float fx = 0, fy = 0, fr = 0;
    int faces = 0;
    for (const TouchButton& b : buttons) {
        if (b.kind != TouchKind::Face) continue;
        fx += b.cx;
        fy += b.cy;
        faces++;
    }
    if (faces && !k.contrast) {
        fx /= float(faces);
        fy /= float(faces);
        for (const TouchButton& b : buttons) {
            if (b.kind == TouchKind::Face) fr = std::max(fr, std::hypot(b.cx - fx, b.cy - fy) + b.rx);
        }
        fr += k.u * 0.14f;
        dl->AddCircleFilled(ImVec2(fx, fy), fr, k.col(rgba(6, 16, 44), 0.32f), 64);
        dl->AddCircle(ImVec2(fx, fy), fr, k.col(kGlassEdge, 0.14f), 64, k.edge);
    }
    for (const TouchButton& b : buttons) {
        const ImVec2 c(b.cx, b.cy);
        const float word = b.word ? std::clamp(b.word_shown, 0.0f, 1.0f) : 0;
        switch (b.kind) {
            case TouchKind::Dpad: touch_dpad(dl, k, b); break;
            case TouchKind::Face: {
                const ImU32 colour = kFaceColours[std::clamp(b.face, 0, 3)];
                const float r = b.held ? b.rx * 0.95f : b.rx;
                touch_disc(dl, k, c, r, b.held ? mix(colour, IM_COL32_WHITE, 0.4f) : mix(colour, kGlassEdge, 0.35f), b.held,
                           mix(colour, IM_COL32_WHITE, 0.15f), mix(colour, rgba(0, 0, 0), 0.35f), colour);
                // With a word, the letter is smaller and goes up to leave it the room.
                touch_text(dl, g_fonts.heavy, r * (1.25f - 0.5f * word), ImVec2(c.x, c.y - r * 0.5f * word), k.col(k.contrast ? kContrastInk : b.held ? IM_COL32_WHITE : colour), b.label);
                if (word > 0) touch_word(dl, k, ImVec2(c.x, c.y + r * 0.24f), r * 1.5f, r * 0.95f, k.col(k.contrast ? kContrastInk : IM_COL32_WHITE, word), b.word);
                break;
            }
            case TouchKind::Shoulder:
                touch_slab(dl, k, c, b.rx, b.ry, b.held);
                touch_text(dl, g_fonts.heavy, b.ry * (1.35f - 0.25f * word), ImVec2(c.x - b.rx * 0.66f * word, c.y), k.col(k.contrast ? kContrastInk : b.held ? IM_COL32_WHITE : kInk), b.label);
                if (word > 0) touch_word(dl, k, ImVec2(c.x + b.rx * 0.2f, c.y), b.rx * 1.3f, b.ry * 1.5f, k.col(k.contrast ? kContrastInk : IM_COL32_WHITE, word), b.word);
                break;
            case TouchKind::Small:
                touch_slab(dl, k, c, b.rx, b.ry, b.held);
                // Start and Select: the word takes the place of a name that says less.
                if (word < 1) touch_text(dl, g_fonts.label, b.ry * 1.2f, c, k.col(k.contrast ? kContrastInk : b.held ? IM_COL32_WHITE : kSkInk, 1 - word), b.label);
                if (word > 0) touch_word(dl, k, c, b.rx * 1.7f, b.ry * 1.5f, k.col(k.contrast ? kContrastInk : IM_COL32_WHITE, word), b.word);
                break;
            case TouchKind::Show: {
                // Discreet: smaller and fainter than the buttons, alone where the eye was.
                TouchInk faint = k;
                faint.a = k.a * (b.held ? 0.9f : 0.55f);
                TouchButton handle = b;
                handle.rx = b.rx * 0.8f;
                touch_disc(dl, faint, c, handle.rx, b.held ? kOnEdge : kGlassEdge, b.held, kOnRight, kOnLeft);
                touch_icon(dl, faint, handle, to_stacked);
                break;
            }
            case TouchKind::Menu:
            case TouchKind::Layout:
            case TouchKind::Hide:
            case TouchKind::Rewind:
            case TouchKind::Turbo:
            case TouchKind::FastForward: {
                const bool ff = b.kind == TouchKind::FastForward || b.kind == TouchKind::Rewind || b.kind == TouchKind::Turbo;
                touch_disc(dl, k, c, b.rx, b.held ? (ff ? kYellow : kOnEdge) : kGlassEdge, b.held, ff ? kOrange : kOnRight,
                           ff ? rgba(200, 80, 10) : kOnLeft);
                touch_icon(dl, k, b, to_stacked);
                break;
            }
        }
    }
}

// ===========================================================================================
// Tests
// ===========================================================================================

SDL_Joystick* attach_virtual_gamepad(const std::string& type_name) {
    const SDL_GamepadType type = SDL_GetGamepadTypeFromString(type_name.c_str());
    // SDL tells the kind of gamepad (its type and its name) from the vendor and product ids.
    static const struct {
        SDL_GamepadType type;
        uint16_t vendor, product;
    } kKnownPads[] = {{SDL_GAMEPAD_TYPE_XBOX360, 0x045E, 0x028E}, {SDL_GAMEPAD_TYPE_XBOXONE, 0x045E, 0x02EA},
                      {SDL_GAMEPAD_TYPE_PS3, 0x054C, 0x0268},     {SDL_GAMEPAD_TYPE_PS4, 0x054C, 0x09CC},
                      {SDL_GAMEPAD_TYPE_PS5, 0x054C, 0x0CE6},     {SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 0x057E, 0x2009}};
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "NTR virtual gamepad";
    for (const auto& pad : kKnownPads) {
        if (pad.type == type) {
            desc.vendor_id = pad.vendor;
            desc.product_id = pad.product;
        }
    }
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    return id ? SDL_OpenJoystick(id) : nullptr;
}

#include "native_kit.h"
#include "team_page.h"
#include "themes.h"
#include "themed_team.h"
#include "page_parts.h"
#include "items_page.h"
#include "equipment_page.h"
#include "techniques_page.h"
#include "shop_page.h"
#include "train_page.h"
#include "pass_page.h"
#include "scout_page.h"
#include "search_page.h"
#include "formation_page.h"
#include "index_page.h"
#include "blog_page.h"
#include "records_page.h"
#include "tally_page.h"
#include "help_page.h"
#include "emblem_page.h"
#include "binder_page.h"
#include "bracket_page.h"
#include "save_page.h"
#include "relations_page.h"
#include "shirts_page.h"
#include "friendly_page.h"
#include "join_page.h"
#include "name_page.h"
#include "title_page.h"
#include "travel_page.h"
#include "gallery_page.h"
#include "extras_page.h"
#include "osaka_page.h"
#include "match_hud.h"
#include "prematch_page.h"
#include "stats_page.h"
#include "order_page.h"
#include "gains_page.h"
#include "dialogue_box.h"
#include "field_map.h"
#include "field_menu.h"
#include "themed_menu.h"
#include "themed_items.h"
#include "themed_parts.h"
#include "themed_equipment.h"
#include "themed_techniques.h"
#include "themed_people.h"
#include "themed_formation.h"
#include "themed_shop.h"
#include "themed_save.h"
#include "themed_infos.h"
#include "themed_help.h"
#include "themed_index.h"
#include "themed_shirts.h"
#include "themed_tally.h"
#include "themed_travel.h"
#include "themed_name.h"
#include "themed_join.h"
#include "themed_train.h"
#include "themed_pass.h"
#include "themed_scout.h"
#include "themed_relations.h"
#include "themed_friendly.h"
#include "themed_gallery.h"
#include "themed_dialogue.h"

void set_page_touch(const PageTouch& touch) { g_kit.touch = touch; }
void forget_page_drag() { g_form_drag = {}, g_team_drag = {}; }
bool page_dragging() { return g_form_drag.place >= 0 || g_team_drag.place >= 0 || g_team_drag.bar; }

void short_message(const char* text, float shown, bool phone) {
    if (shown <= 0 || !text || !*text) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float saved_u = g_u;
    g_u = overlay_unit(io);
    const float margin = U(10), pad = U(12);
    const std::string words = with_glyphs(text, g_fonts.label);
    const float wrap = std::min(U(420), io.DisplaySize.x - (margin + pad) * 2);
    const ImVec2 ts = text_size(g_fonts.label, 14, words.c_str(), wrap);
    const ImVec2 size(ts.x + pad * 2, ts.y + U(14));
    const float slide = (1 - shown) * U(8);
    const ImVec2 lo = phone ? ImVec2(std::floor((io.DisplaySize.x - size.x) / 2), margin - slide)
                            : ImVec2(margin, std::floor(io.DisplaySize.y - margin - size.y + slide));
    const ImVec2 hi(lo.x + size.x, lo.y + size.y);
    const int first = dl->VtxBuffer.Size;
    theme_panel(dl, lo, hi, kTheme.round_button);
    text_at(dl, g_fonts.label, 14, ImVec2(lo.x + pad, lo.y + U(7)), kTheme.ink, words.c_str(), wrap);
    for (int i = first; i < dl->VtxBuffer.Size; i++) dl->VtxBuffer[i].col = faded(dl->VtxBuffer[i].col, shown);
    g_u = saved_u;
}

}  // namespace ntr::ui
