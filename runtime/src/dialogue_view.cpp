// Reads the story's dialogue box from the game (ntr/dialogue_box.h, docs/features/DIALOGUE-BOX.md): its text from the
// window's object, its pictures from the polygons the 3D engine was about to draw.
//
// Offsets: found by reading SetName, ShowText and Dialogue_WriteLetters of the French cartridges, then checked on
// the DS's own picture. They are the same on the other European cartridges, whose code game_address.h finds.
#include <ntr/dialogue_box.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string_view>
#include <unordered_map>

#include <ntr/guest.h>
#include <ntr/ie_mod_api.h>

#include "../game/state.h"
#include "art2d.h"
#include "game.h"
#include "game_address.h"
#include "game_text.h"
#include "mod_hooks.h"
#include "runtime.h"

namespace ntr {

#ifdef NTR_EUROPEAN

namespace {

// --- The window's object -----------------------------------------------------------------------------------------

#if NTR_BP_GAME == 1
constexpr const char* kSetName = "0x020563a8";  // (window, name, ...): null keeps the name there is
constexpr uint32_t kShowText = 0x020569E4;
constexpr uint32_t kWindow = 0x2B58;  // from event_manager
constexpr uint32_t kLater = 4;        // the window has one more picture than IE2's: what follows is that much further
constexpr uint32_t kTextureSize = 0x60, kTexturePlace = 0x48, kTextureWide = 0x40, kTextureTall = 0x41;
#else
constexpr const char* kSetName = "0x02056814";
constexpr uint32_t kShowText = 0x02056EC0;
constexpr uint32_t kWindow = 0x2B5C;
constexpr uint32_t kLater = 0;
constexpr uint32_t kTextureSize = 0x34, kTexturePlace = 0x1C, kTextureWide = 0x12, kTextureTall = 0x13;  // the sizes as TEXIMAGE_PARAM codes them
#endif
constexpr uint32_t kFlags = 0x10;  // 1 there is one, 2 it is shown, 4 the page is written, 0x100 the line ends with a choice
constexpr uint32_t kYesNo = 0x2C;  // the texture of « Oui / Non »
constexpr uint32_t kMainSprite = 0x36 + kLater, kBoxSprite = 0x38 + kLater;
constexpr uint32_t kRubySprite = 0x1C68 + kLater, kTextSprite = 0x1C6C + kLater;
constexpr uint32_t kText = 0x1C78 + kLater, kTextRoom = 0x200;  // the whole line: rows \n, pages \f
constexpr uint32_t kPageLetters = 0x1E80 + kLater;  // letters of the page, then those shown, then those shown in the line
constexpr uint32_t kAnswersTexture = 0x1E90 + kLater, kAnswerCount = 0x1E94 + kLater, kAnswer = 0x1E95 + kLater;
constexpr uint32_t kSpritesPointer = kShowText + 0xE0;  // ShowText's literal: the pointer to the sprite manager

// The parts of the main sprite, from 0. The labels are pictures put where the name goes: the « Info. » of what a match
// won or lost.
constexpr int kPartName = 0, kPartTab = 1, kPartArrow = 2, kPartLabels = 3, kPartFaces = 5, kPartFacesEnd = 13, kPartAnswers = 13;

bool in_ram(uint32_t p, uint32_t size) { return p >= 0x02000000u && p < 0x02400000u - size && !(p & 3); }
int16_t half(uint32_t at) { return int16_t(rd16(at)); }

uint32_t window() {
    const game::State* state = game_state();
    return state ? state->cartridge()[game::Symbol::event_manager] + kWindow : 0;
}

struct Sprites {
    uint32_t textures = 0, sprites = 0;
    int texture_count = 0, sprite_count = 0;

    bool read() {
        const uint32_t pointer = rd32(kSpritesPointer);
        const uint32_t manager = in_ram(pointer, 4) ? rd32(pointer) : 0;
        if (!in_ram(manager, 0x40)) return false;
        textures = rd32(manager + 4), texture_count = rd16(manager + 8);
        sprites = rd32(manager + 0x1C), sprite_count = int(rd32(manager + 0x20));
        return texture_count > 0 && texture_count < 0x400 && sprite_count > 0 && sprite_count < 0x1000 &&
               in_ram(textures, uint32_t(texture_count) * kTextureSize) && in_ram(sprites, uint32_t(sprite_count) * 0x20);
    }
    uint32_t sprite(int id) const { return id >= 1 && id <= sprite_count ? sprites + 0x20u * uint32_t(id - 1) : 0; }
    // A part of a sprite, from 0; 0 when it has none.
    uint32_t part(uint32_t sprite, int index) const {
        const uint32_t parts = sprite ? rd32(sprite) : 0;
        return parts && index < rd8(sprite + 6) && in_ram(parts, 0x60u * rd8(sprite + 6)) ? parts + 0x60u * uint32_t(index) : 0;
    }
    // Where the texture is, as TEXIMAGE_PARAM says it.
    bool place(int texture, uint16_t& out) const {
        if (texture < 1 || texture > texture_count) return false;
        out = rd16(textures + kTextureSize * uint32_t(texture - 1) + kTexturePlace);
        return true;
    }
};

using Piece = DialoguePiece;
using Kinds = std::map<uint16_t, Piece::Kind>;

DialogueStyle g_style = DialogueStyle::None;
bool g_redrawn = false;  // the pictures' outlines are straightened ([video] hd_textures)

Kinds read_kinds() {
    Kinds out;
    const uint32_t w = window();
    Sprites s;
    if (!w || !(rd32(w + kFlags) & 1) || !s.read()) return out;
    const auto add = [&](uint32_t part, Piece::Kind kind) {
        uint16_t place;
        if (part && s.place(rd8(part), place)) out.try_emplace(place, kind);
    };
    const uint32_t main = s.sprite(half(w + kMainSprite)), box = s.sprite(half(w + kBoxSprite));
    for (int i = 0; i < 4; i++) add(s.part(box, i), Piece::Frame);
    if (out.empty()) return out;
    add(s.part(main, kPartName), Piece::Name);
    add(s.part(main, kPartTab), Piece::Tab);
    add(s.part(main, kPartArrow), Piece::Arrow);
    for (int i = kPartFaces; i < kPartFacesEnd; i++) add(s.part(main, i), Piece::Face);
    for (int i = kPartAnswers; i < rd8(main + 6); i++) add(s.part(main, i), Piece::Answers);
    add(s.part(s.sprite(half(w + kTextSprite)), 0), Piece::Letters);
    add(s.part(s.sprite(half(w + kRubySprite)), 0), Piece::Letters);
    if (g_style == DialogueStyle::Ours)  // our box says it without
        for (int i = kPartLabels; i < kPartFaces; i++) add(s.part(main, i), Piece::Tab);
    return out;
}

Kinds g_kinds;  // of the 3D picture drawn last

void lift_places(std::vector<uint16_t>& places, size_t& frames) {
    g_kinds = read_kinds();
    for (const auto& [place, kind] : g_kinds)
        if (kind == Piece::Frame) places.push_back(place);
    frames = places.size();
    for (const auto& [place, kind] : g_kinds)
        if (kind != Piece::Frame) places.push_back(place);
}

// --- The pictures ------------------------------------------------------------------------------------------------

constexpr int kZoom = 4;

uint64_t hash_of(const std::vector<uint8_t>& bytes) {
    uint64_t hash = 0xCBF29CE484222325ull;
    for (size_t i = 0; i + 4 <= bytes.size(); i += 4) {
        uint32_t v;
        std::memcpy(&v, &bytes[i], 4);
        hash = (hash ^ v) * 0x100000001B3ull;
    }
    return hash ? hash : 1;
}

// The picture four times larger: the game's own dots or, with g_redrawn, its outlines straightened (art2d.h); then the
// edge against nothing is smoothed too, since it goes over the finished picture.
DialoguePicture enlarge(const DialoguePicture& in) {
    DialoguePicture out{in.id, in.w * kZoom, in.h * kZoom, {}, kZoom, g_redrawn};
    out.rgba.resize(size_t(out.w) * size_t(out.h) * 4);
    std::vector<uint16_t> pixels(size_t(in.w) * size_t(in.h));
    for (size_t i = 0; i < pixels.size(); i++) {
        const uint8_t* p = &in.rgba[i * 4];
        pixels[i] = p[3] ? uint16_t(art2d::kDrawn | p[0] >> 3 | p[1] >> 3 << 5 | p[2] >> 3 << 10) : uint16_t(0);
    }
    for (int y = 0; y < in.h; y++) {
        for (int x = 0; x < in.w; x++) {
            const size_t at = size_t(y) * size_t(in.w) + size_t(x);
            const auto pixel = [&](int k) { return &out.rgba[(size_t(y * kZoom + k / kZoom) * size_t(out.w) + size_t(x * kZoom + k % kZoom)) * 4]; };
            for (int k = 0; k < kZoom * kZoom; k++) std::memcpy(pixel(k), &in.rgba[at * 4], 4);
            if (!g_redrawn) continue;
            const art2d::Corners cuts = art2d::find_corners(&pixels[at], x, y, in.w, in.h);
            for (int q = 0; q < 4; q++) {
                const uint32_t cut = art2d::cut_of(cuts, q);
                if (!cut) continue;
                const uint16_t* cover = art2d::cover(kZoom, cut, q);
                const uint8_t* from = &in.rgba[(art2d::from_row(cuts, q) ? at + size_t(ptrdiff_t(art2d::side_y(q)) * in.w)
                                                                         : at + size_t(ptrdiff_t(art2d::side_x(q)))) * 4];
                for (int k = 0; k < kZoom * kZoom; k++) {
                    uint8_t* to = pixel(k);
                    const uint32_t b = cover[k], a = 256 - b, wa = a * to[3], wb = b * from[3];
                    if (!b) continue;
                    if (!(wa + wb)) {  // all of it cut, towards nothing
                        to[3] = 0;
                        continue;
                    }
                    for (int c = 0; c < 3; c++) to[c] = uint8_t((to[c] * wa + from[c] * wb) / (wa + wb));  // not darkened by what is not drawn
                    to[3] = uint8_t((wa + wb) / 256);
                }
            }
        }
    }
    return out;
}

// The colour of what is not drawn is that of its nearest drawn neighbour, so that a smooth enlargement has no dark edge.
void bleed(DialoguePicture& p) {
    std::vector<uint8_t> before = p.rgba;
    for (int y = 0; y < p.h; y++) {
        for (int x = 0; x < p.w; x++) {
            uint8_t* to = &p.rgba[(size_t(y) * size_t(p.w) + size_t(x)) * 4];
            if (to[3]) continue;
            int sum[3] = {}, n = 0;
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
                    if (x + dx < 0 || y + dy < 0 || x + dx >= p.w || y + dy >= p.h) continue;
                    const uint8_t* from = &before[(size_t(y + dy) * size_t(p.w) + size_t(x + dx)) * 4];
                    if (from[3]) sum[0] += from[0], sum[1] += from[1], sum[2] += from[2], n++;
                }
            }
            if (n) to[0] = uint8_t(sum[0] / n), to[1] = uint8_t(sum[1] / n), to[2] = uint8_t(sum[2] / n);
        }
    }
}

// The game's pictures drawn again, by content: a face comes back at every line.
std::unordered_map<uint64_t, DialoguePicture> g_pictures;
size_t g_pictures_size = 0;  // bytes
constexpr size_t kPicturesRoom = 64u << 20;

const DialoguePicture* keep(DialoguePicture&& large) {
    bleed(large);
    g_pictures_size += large.rgba.size();
    return &g_pictures.emplace(large.id, std::move(large)).first->second;
}

// A mod's picture at the size of the game's own once enlarged: the two can be parts of the same face.
DialoguePicture resized(const Gpu3dPicture& in, uint64_t id, int w, int h) {
    DialoguePicture out{id, w, h, {}, kZoom, true};
    out.rgba.resize(size_t(w) * size_t(h) * 4);
    const int step = std::max(1, in.w / w);  // both are a power of two times the game's
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t sum[3] = {}, alpha = 0;
            for (int k = 0; k < step * step; k++) {
                const size_t sx = size_t(x) * size_t(in.w) / size_t(w) + size_t(k % step), sy = size_t(y) * size_t(in.h) / size_t(h) + size_t(k / step);
                const uint8_t* from = &in.rgba[(sy * size_t(in.w) + sx) * 4];
                for (int c = 0; c < 3; c++) sum[c] += uint32_t(from[c]) * from[3];
                alpha += from[3];
            }
            uint8_t* to = &out.rgba[(size_t(y) * size_t(w) + size_t(x)) * 4];
            for (int c = 0; c < 3; c++) to[c] = alpha ? uint8_t(sum[c] / alpha) : uint8_t(0);
            to[3] = uint8_t(alpha / uint32_t(step * step));
        }
    }
    return out;
}

const DialoguePicture* picture_of(const Gpu3dLifted& p, bool replaced) {
    if (replaced && p.replaced) {
        const uint64_t id = (p.replaced->serial + 1) * 0x9E3779B97F4A7C15ull;
        if (const auto it = g_pictures.find(id); it != g_pictures.end()) return &it->second;
        const int w = 8 << (p.teximage >> 20 & 7), h = 8 << (p.teximage >> 23 & 7);
        return keep(resized(*p.replaced, id, w * kZoom, h * kZoom));
    }
    DialoguePicture picture;
    gpu3d_read_texture(p.teximage, p.palette, picture.rgba, picture.w, picture.h);
    picture.id = hash_of(picture.rgba);
    if (g_redrawn) picture.id = (picture.id ^ 1) * 0x9E3779B97F4A7C15ull | 1;
    if (const auto it = g_pictures.find(picture.id); it != g_pictures.end()) return &it->second;
    return keep(enlarge(picture));
}

// A part of a picture, or two put one over the other (a face and its eyes), as one of its own.
void put(DialoguePicture& out, const DialoguePicture& in, bool mirrored) {
    if (out.rgba.empty()) out.w = in.w, out.h = in.h, out.zoom = in.zoom, out.rgba.resize(in.rgba.size());
    if (out.w != in.w || out.h != in.h) return;
    out.smooth |= in.smooth;
    for (int y = 0; y < in.h; y++) {
        for (int x = 0; x < in.w; x++) {
            const uint8_t* from = &in.rgba[(size_t(y) * size_t(in.w) + size_t(mirrored ? in.w - 1 - x : x)) * 4];
            uint8_t* to = &out.rgba[(size_t(y) * size_t(in.w) + size_t(x)) * 4];
            const uint32_t a = from[3], b = to[3] * (255 - a) / 255;
            if (!(a + b)) {
                if (!to[3]) std::memcpy(to, from, 3);
                continue;
            }
            for (int c = 0; c < 3; c++) to[c] = uint8_t((from[c] * a + to[c] * b) / (a + b));
            to[3] = uint8_t(a + b);
        }
    }
}

// --- The name ----------------------------------------------------------------------------------------------------

// The window keeps the name as a picture only: its letters are read when the game gives them, then known again by the
// picture (a savestate brings the picture back, not the letters).
std::string g_name;
bool g_name_known = false;  // it is the one of the line said now: not after a savestate
int g_name_age = -1;  // frames of the game since; -1: long ago
std::unordered_map<uint64_t, std::string> g_names;
const int kOwner = 0;

int name_given(IeHookCall* call, void*) {
    if (const uint32_t at = call->args[1]; at >= 0x02000000u && at < 0x02800000u - 0x40) {
        uint8_t letters[0x40];
        size_t size = 0;
        while (size < sizeof letters && (letters[size] = rd8(at + uint32_t(size))) != 0) size++;
        g_name = game_text(letters, size);
        g_name_age = 0;
        g_name_known = true;
    }
    return IE_HOOK_CONTINUE;
}

std::string name_of(uint64_t picture) {
    if (g_name_age < 0) {
        const auto it = g_names.find(picture);
        return it != g_names.end() ? it->second : std::string();
    }
    if (g_name_age > 6) {  // the picture is that name's by now
        if (g_names.size() > 2000) g_names.clear();
        g_names[picture] = g_name;
        g_name_age = -1;
    }
    return g_name;
}

// --- The answers -------------------------------------------------------------------------------------------------

// A picture too, the same few in all the game: their words, by the picture (hash_of). « Oui / Non » is known by its place.
struct Answers {
    uint64_t picture;
    std::vector<std::string> words;
};
const Answers kAnswers[] = {
    {0xE47A465F4A551DF4, {"Acheter", "Vendre", "Quitter"}},                      // shdn_w06, the shops
    {0x01E4D4F686CB8A11, {"Buy", "Sell", "Cancel"}},                             //
    {0x18C7EA987DA56BB9, {"Solo", "Multijoueur", "Quitter"}},                    // hmd_w02 of IE1
    {0x4434016EFAE06B9F, {"Story", "Connect", "Cancel"}},                        //
    {0x64589CF2DDC866E3, {"Solo", "Multi 1", "Multi 2", "Multi 3", "Quitter"}},  // hmd_w02 of IE2
    {0x10FFBF11E2BE7B45, {"Carte", "Caravane", "Retour"}},                       // gmapdn_w01
    {0xAE8C378D1341B5F7, {"Match", "Résultats", "Retour"}},                      // jsd_w01
    {0x1F6F95FE0915318F, {"Recrutement", "Transfert", "Quitter"}},               // mln_w04
};

std::vector<std::string> yes_and_no() {
    const std::string_view language = NTR_LANGUAGE;
    if (language == "en") return {"Yes", "No"};
    if (language == "sp") return {"Sí", "No"};
    if (language == "it") return {"Sì", "No"};
    return {"Oui", "Non"};
}

// The words of that piece of the box, a mod's picture of it or not.
std::vector<std::string> answers_of(const Gpu3dLifted& p) {
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    gpu3d_read_texture(p.teximage, p.palette, rgba, w, h);
    const uint64_t id = hash_of(rgba);
    for (const Answers& known : kAnswers)
        if (known.picture == id) return known.words;
    return {};
}

// --- The words ---------------------------------------------------------------------------------------------------

uint32_t wide_colour(uint16_t c) {
    const auto wide = [](uint32_t v) { return v << 3 | v >> 2; };
    return wide(c & 31) << 16 | wide(c >> 5 & 31) << 8 | wide(c >> 10 & 31);
}

void read_text(uint32_t w, const Sprites& s, DialogueView& out) {
    uint8_t text[kTextRoom + 1] = {};
    for (uint32_t i = 0; i < kTextRoom; i++) text[i] = rd8(w + kText + i);
    const int total = rd8(w + kPageLetters), shown = rd8(w + kPageLetters + 1), so_far = rd8(w + kPageLetters + 2);
    const uint32_t sprite = s.sprite(half(w + kTextSprite));
    if (!sprite) return;
    out.text_x = float(int32_t(rd32(sprite + 8))) / 4096, out.text_y = float(int32_t(rd32(sprite + 0xC))) / 4096;
    out.shown = std::min(shown, total);
    int letter = -std::max(0, so_far - shown);  // the pages before come first
    for (size_t i = 0; i < kTextRoom && text[i] && letter < total;) {
        if (text[i] == '\n' || text[i] == '\f') {
            if (letter > 0 && text[i] == '\n') out.rows.emplace_back();
            i++;
            continue;
        }
        DialogueLetter l;
        size_t used = game_char(&text[i], kTextRoom - i, l.c);
        if (!used) used = text[i] >= 0x81 && (text[i] <= 0x9F || text[i] >= 0xE0) ? 2 : 1, l.c = '?';
        i += used;
        if (letter++ < 0) continue;
        if (const uint32_t part = s.part(sprite, letter - 1)) {
            l.rgb = wide_colour(rd16(part + 6));
            l.x = float(int32_t(rd32(part + 0x1C))) / 4096, l.y = float(int32_t(rd32(part + 0x20))) / 4096;
            l.w = float(half(part + 8));
        }
        if (out.rows.empty()) out.rows.emplace_back();
        out.rows.back().push_back(l);
    }
}

DialoguePicture g_face;

}  // namespace

void dialogue_view_frame(DialogueStyle style, bool jumped, bool redrawn) {
    g_style = style;
    g_redrawn = redrawn;
    gpu3d_set_lift(style != DialogueStyle::None ? lift_places : nullptr);
    if (jumped) g_name_age = -1, g_name_known = false;  // the name given last is not the one of this line
    else if (g_name_age >= 0) g_name_age++;
}

std::pair<int, int> sprite_picture_size(uint32_t part) {
    Sprites s;
    const int texture = rd8(part);
    if (!s.read() || texture < 1 || texture > s.texture_count) return {};
    const uint32_t at = s.textures + kTextureSize * uint32_t(texture - 1);
    return {8 << (rd8(at + kTextureWide) & 7), 8 << (rd8(at + kTextureTall) & 7)};
}

void dialogue_view_install_hooks() {
    static bool done = false;
    if (done || modhooks::locked()) return;
    done = true;
    modhooks::Target target;
    std::string error;
    if (!modhooks::resolve(kSetName, target, error) || modhooks::add(&kOwner, target, IE_HOOK_PRE, name_given, nullptr) < 0)
        NTR_LOG("[dialogue] the names are the game's pictures: %s\n", error.c_str());
}

bool dialogue_open() {
    const uint32_t w = window();
    return w && rd32(w + kFlags) & 2;
}

bool dialogue_view(DialogueView& out, bool page) {
    out = {};
    const uint32_t w = window();
    const uint32_t flags = w ? rd32(w + kFlags) : 0;
    Sprites s;
    if (!(flags & 1) || !s.read()) return false;
    std::vector<Gpu3dLifted> lifted = gpu3d_lifted();
    if (lifted.empty()) return false;
    std::stable_sort(lifted.begin(), lifted.end(), [](const Gpu3dLifted& a, const Gpu3dLifted& b) { return a.depth > b.depth; });
    if (g_pictures_size > kPicturesRoom) g_pictures.clear(), g_pictures_size = 0;  // before any is pointed at
    std::vector<Piece>& pieces = out.pieces;
    const bool sharp = g_style == DialogueStyle::Sharp;
    bool frame = false, letters = false;
    float right = 0;
    for (const Gpu3dLifted& p : lifted) {
        const auto kind = g_kinds.find(uint16_t(p.teximage));
        if (kind == g_kinds.end()) continue;
        if (kind->second == Piece::Frame) frame = true, right = std::max(right, p.x1);
        letters |= kind->second == Piece::Letters;
        if (kind->second == Piece::Arrow) {  // its colour goes from 31 to 16 as it blinks
            out.waiting = true;
            out.beat = std::clamp((float(p.rgb[0] + p.rgb[1] + p.rgb[2]) / 3 - 16) / 15, 0.0f, 1.0f);
        }
        if (!sharp && kind->second != Piece::Name && kind->second != Piece::Face && kind->second != Piece::Answers) continue;  // ours has its own
        if (kind->second == Piece::Answers) out.answers = answers_of(p);
        Piece& piece = pieces.emplace_back();
        piece.kind = kind->second;
        piece.x0 = p.x0, piece.y0 = p.y0, piece.x1 = p.x1, piece.y1 = p.y1;
        piece.rgb = wide_colour(uint16_t(p.rgb[0] | p.rgb[1] << 5 | p.rgb[2] << 10));
        piece.alpha = float(p.alpha) / 31;
        if (piece.kind == Piece::Letters) continue;  // drawn from the words
        piece.picture = picture_of(p, piece.kind != Piece::Name);  // a name is known by the game's own
        const float tw = float(piece.picture->w / kZoom), th = float(piece.picture->h / kZoom);
        piece.u0 = p.u0 / tw, piece.u1 = p.u1 / tw, piece.v0 = p.v0 / th, piece.v1 = p.v1 / th;
    }
    if (!frame) return false;
    out.open = std::clamp(right / 256, 0.0f, 1.0f);
    out.light = gpu2d_light();
    read_text(w, s, out);
    if (!letters && !page) out.shown = 0;  // while the box opens, the count is still that of the page before

    // Who speaks: the brightest face, the other one is dimmed. A face is two pictures at the same place.
    const Piece* best = nullptr;
    constexpr float unit = 8;  // a step of colour, seen through a full alpha
    const auto light = [](const Piece& p) { return float((p.rgb >> 16 & 255) + (p.rgb >> 8 & 255) + (p.rgb & 255)) * p.alpha; };
    for (const Piece& p : pieces) {
        if (p.kind == Piece::Name) {
            out.name = name_of(p.picture->id);
            if (out.name.empty()) out.name_picture = p.picture;
        } else if (p.kind == Piece::Answers) {
            out.answers_picture = p.picture;
            out.answers_u0 = p.u0, out.answers_v0 = p.v0, out.answers_u1 = p.u1, out.answers_v1 = p.v1;
        } else if (p.kind == Piece::Face && (!best || light(p) > light(*best) + unit)) {
            best = &p;
        }
    }
    if (page && out.name.empty() && !out.name_picture && g_name_known) out.name = g_name;
    if (best) {
        const auto part = [&](const Piece& p) { return p.kind == Piece::Face && std::fabs(p.x0 - best->x0) < 2 && light(p) > light(*best) - unit; };
        uint64_t id = 0;
        for (const Piece& p : pieces)
            if (part(p)) id = (id ^ p.picture->id ^ uint64_t(p.u0 > p.u1)) * 0x100000001B3ull;
        if (id != g_face.id) {
            g_face = {};
            for (const Piece& p : pieces)
                if (part(p)) put(g_face, *p.picture, p.u0 > p.u1);
            g_face.id = id;
        }
        out.face = &g_face;
    }

    if ((flags & 0x104) == 0x104) {  // like the DS, which shows the answers once the question is written
        out.answer_count = std::clamp<int>(rd8(w + kAnswerCount), 0, 8);
        out.chosen = std::clamp<int>(int8_t(rd8(w + kAnswer)), 0, std::max(0, out.answer_count - 1));
        if (out.answer_count == 2 && rd32(w + kAnswersTexture) == rd32(w + kYesNo)) out.answers = yes_and_no();
    }
    if (int(out.answers.size()) != out.answer_count) out.answers.clear();  // the game's own picture then
    return true;
}

#else

void dialogue_view_frame(DialogueStyle, bool, bool) {}
void dialogue_view_install_hooks() {}
std::pair<int, int> sprite_picture_size(uint32_t) { return {}; }
bool dialogue_view(DialogueView&, bool) { return false; }
bool dialogue_open() { return false; }

#endif

}  // namespace ntr
