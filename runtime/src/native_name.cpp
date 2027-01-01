// The page of the name entry (native_name.h). The cartridge's scene (overlay 40 of IE1, 45 of IE2) goes on under it: the page
// puts its cursor on a key and presses A, so the letters, the sounds, the names it refuses and what follows are its own.
// Only a letter typed on the player's keyboard is written by the page, as the scene writes one.
// docs/features/NATIVE-SCREENS.md.
#include <ntr/native_name.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

#include "game_text.h"
#include "native_game.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kObject = per_game(0x02169B44u, 0x0216CAC4u);   // the scene's table of functions
// The scene before it in a new game: « Choisissez un nom pour votre fichier de sauvegarde », which the page says itself.
constexpr uint32_t kExplainsScene = 0x0B, kExplains = per_game(0x0211E2B0u, 0x02121E60u);
constexpr uint32_t kPutCursor = per_game(0x02166B5Cu, 0x02169ADCu);  // (scene, key, scene + kCursor)
constexpr uint32_t kDrawKeys = per_game(0x02167528u, 0x0216A4A8u), kDrawName = per_game(0x021678D8u, 0x0216A858u);  // (scene)

// The scene: where it is (4: it takes the buttons, 5: it leaves), what it shows and will show (0 the keys, 1 a refusal), the
// cursor (what it is on, the key's number), which keyboard, capitals and the capital of one letter, the two keyboards (where,
// their size).
constexpr uint32_t kState = 0x34, kMode = 0x38, kNextMode = 0x3C, kCursor = 0x64, kCursorKey = 0x68, kKeyboard = 0x70,
                   kCapitals = 0xA1, kShift = 0xA2, kKeyboards = 0xD4;
constexpr uint32_t kReady = 4, kLeaves = 5;
constexpr uint32_t kOnOk = 0x0A, kOnBack = 0x0D;
// The name: what it is for, how long, its letters.
constexpr uint32_t kName = per_game(0x020C5014u, 0x020C4A14u), kUse = 4, kLength = 8, kLetters = 0x14;
constexpr uint32_t kMost = 11;
constexpr uint16_t kStart = 8;
constexpr uint32_t kForSearch = 1, kForNewTeam = 2, kForTeam = 3;  // a new team's name cannot be left without one
constexpr uint32_t kSoundLetter = 1, kSoundMove = 8, kSoundNo = 9;

// A key of the cartridge: its letter with the capitals, without, with the capital of one letter; its kind; its place; the
// keys around it.
constexpr uint32_t kKeySize = 0x14, kMostKeys = 80;
enum GameKey : int { kLetter = 0, kCapitalsKey = 1, kAccentsKey = 3, kEraseKey = 4, kOkKey = 5, kSpaceKey = 7 };
struct Keyboard {
    uint32_t at = 0, count = 0;
    int kind(uint32_t i) const { return rd16(at + kKeySize * i + 6); }
    uint16_t letter(uint32_t i, uint32_t which) const { return rd16(at + kKeySize * i + 2 * which); }
};
Keyboard keyboard(uint32_t object, uint32_t which) {
    const uint32_t at = rd32(object + kKeyboards + 12 * which), size = rd32(object + kKeyboards + 12 * which + 4);
    return valid(at) ? Keyboard{at, std::min(size / kKeySize, kMostKeys)} : Keyboard{};
}

int g_frames = 0, g_leaving = 0;  // of the picture only
std::string g_refused;            // the name the game refused

uint32_t scene_object() {
    const uint32_t object = scene_object_of(0);
    return valid(object) && rd32(object) == kObject ? object : 0;
}

bool explains() {
    const uint32_t object = scene_object_of(0);
    return valid(object) && rd32(object) == kExplains && scene_now() == kExplainsScene;
}

bool two_bytes(uint8_t b) { return (b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC); }
std::string in_window(uint16_t letter) {
    const uint8_t bytes[2] = {uint8_t(letter), uint8_t(letter >> 8)};
    return bytes[0] == ' ' ? " " : bytes[0] ? game_text(bytes, two_bytes(bytes[0]) ? 2 : 1) : "";
}

std::vector<uint8_t> name_bytes() {
    std::vector<uint8_t> out;
    for (uint32_t i = 0; i < kMost + 1 && rd8(kName + kLetters + i); i++) out.push_back(rd8(kName + kLetters + i));
    return out;
}

// The keys as the window has them: the letters where the cartridge's language has them on a keyboard, five lines, each
// key one of the cartridge's.
constexpr std::string_view kFrenchRows[4] = {"1234567890-=", "azertyuiop[]", "qsdfghjklm;'", "wxcvbn,./"};
constexpr std::string_view kOtherRows[4] = {"1234567890-=", "qwertyuiop[]", "asdfghjkl;'/", "zxcvbnm,."};
constexpr bool kFrench = std::string_view(NTR_LANGUAGE) == "fr";

std::vector<NameKey> keys_of(uint32_t object, float& columns) {
    const bool accents = rd32(object + kKeyboard) == 1;
    const Keyboard k = keyboard(object, accents);
    const uint32_t which = rd8(object + kCapitals) ? 0 : rd8(object + kShift) ? 2 : 1;
    std::vector<NameKey> keys;
    const auto add = [&](NameKeyKind kind, int row, float x, float width, uint32_t i) {
        keys.push_back({kind, row, x, width, kind == NameKeyKind::Letter ? in_window(k.letter(i, which)) : "", int(i)});
    };
    const auto special = [&](int kind, NameKeyKind as, int row, float x, float width) {
        for (uint32_t i = 0; i < k.count; i++)
            if (k.kind(i) == kind) return add(as, row, x, width, i);
    };
    columns = accents ? 13.0f : 12.0f;
    if (accents) {
        for (uint32_t i = 0, n = 0; i < k.count && n < 52; i++) {
            if (k.kind(i) != kLetter || in_window(k.letter(i, which)).empty()) continue;
            add(NameKeyKind::Letter, int(n / 13), float(n % 13), 1, i), n++;
        }
        special(kAccentsKey, NameKeyKind::Accents, 4, 0, 3);
        special(kSpaceKey, NameKeyKind::Space, 4, 3, 4);
        special(kEraseKey, NameKeyKind::Erase, 4, 7, 3);
        special(kOkKey, NameKeyKind::Ok, 4, 10, 3);
        return keys;
    }
    const std::string_view* const rows = kFrench ? kFrenchRows : kOtherRows;
    for (int row = 0; row < 4; row++) {
        float x = 0;
        for (const char c : rows[row])
            for (uint32_t i = 0; i < k.count; i++)
                if (k.kind(i) == kLetter && k.letter(i, 1) == uint8_t(c)) {
                    add(NameKeyKind::Letter, row, x++, 1, i);
                    break;
                }
    }
    special(kEraseKey, NameKeyKind::Erase, 3, 9, 3);
    special(kCapitalsKey, NameKeyKind::Capitals, 4, 0, 2);
    special(kAccentsKey, NameKeyKind::Accents, 4, 2, 2);
    special(kSpaceKey, NameKeyKind::Space, 4, 4, 5);
    special(kOkKey, NameKeyKind::Ok, 4, 9, 3);
    return keys;
}

int cursor_in(uint32_t object, const std::vector<NameKey>& keys) {
    const int key = int(rd32(object + kCursorKey));
    for (size_t i = 0; i < keys.size(); i++)
        if (rd32(object + kCursor) == kOnOk ? keys[i].kind == NameKeyKind::Ok : keys[i].game_key == key) return int(i);
    return keys.empty() ? -1 : 0;  // the capital of one letter, and the way back, have no key here
}

// The key on the line above or below that is nearest, or the next one of the line; around at the ends.
int next_key(const std::vector<NameKey>& keys, int from, int dx, int dy) {
    const NameKey& k = keys[size_t(from)];
    const float middle = k.x + k.width / 2;
    int best = from;
    for (int line = 1; line <= kNameRows && best == from; line++) {
        float far = 1000;
        const int row = dy ? (k.row + dy * line + 2 * kNameRows) % kNameRows : k.row;
        for (int i = 0; i < int(keys.size()); i++) {
            const NameKey& to = keys[size_t(i)];
            if (to.row != row || i == from) continue;
            float d = std::abs(to.x + to.width / 2 - middle);
            if (dy) d = middle >= to.x && middle < to.x + to.width ? 0 : d;
            else if ((to.x > k.x) != (dx > 0)) d = 100 - d;  // past the end
            if (d < far) far = d, best = i;
        }
    }
    return best;
}

// A letter as the cartridge writes it, 0: it has none. One it does not have loses its accent.
uint16_t to_game(uint32_t object, char32_t typed) {
    const auto find = [&](char32_t c) -> uint16_t {
        if (c == ' ') return ' ';
        for (uint32_t b = 0; b < 2; b++) {
            const Keyboard k = keyboard(object, b);
            for (uint32_t i = 0; i < k.count; i++)
                for (uint32_t which = 0; k.kind(i) == kLetter && which < 3; which++) {
                    const uint16_t letter = k.letter(i, which);
                    const uint8_t bytes[2] = {uint8_t(letter), uint8_t(letter >> 8)};
                    char32_t is = 0;
                    if (bytes[0] && game_char(bytes, two_bytes(bytes[0]) ? 2 : 1, is) && is == c) return letter;
                }
        }
        return 0;
    };
    if (const uint16_t letter = find(typed)) return letter;
    static constexpr std::u32string_view kAccented = U"àâäáãåçéèêëíìîïñóòôöõúùûüýÿÀÂÄÁÃÅÇÉÈÊËÍÌÎÏÑÓÒÔÖÕÚÙÛÜÝ’";
    static constexpr std::u32string_view kPlain = U"aaaaaaceeeeiiiinooooouuuuyyAAAAAACEEEEIIIINOOOOOUUUUY'";
    static_assert(kAccented.size() == kPlain.size());
    const size_t i = kAccented.find(typed);
    return i == std::u32string_view::npos ? uint16_t(0) : find(kPlain[i]);
}

void type(const Game& game, uint32_t object, char32_t typed) {
    const uint16_t letter = to_game(object, typed);
    const uint32_t length = rd32(kName + kLength), size = two_bytes(uint8_t(letter)) ? 2 : 1;
    if (!letter || length + size > kMost) return sound(game, kSoundNo);
    wr8(kName + kLetters + length, uint8_t(letter));
    if (size == 2) wr8(kName + kLetters + length + 1, uint8_t(letter >> 8));
    wr8(kName + kLetters + length + size, 0);
    wr32(kName + kLength, length + size);
    if (rd8(object + kShift)) wr8(object + kShift, 0), game(kDrawKeys, {object});
    game(kDrawName, {object});
    sound(game, kSoundLetter);
}

}  // namespace

bool native_name_open() { return over_on() && (scene_object() || explains()); }
void native::name_forget() { g_frames = g_leaving = 0, g_refused.clear(); }

uint16_t native::name_frame(const Game& game, PageInput in) {
    using enum team::Key;
    if (explains()) return name_forget(), uint16_t(kA);
    const uint32_t object = scene_object(), now = rd32(object + kState);
    if (now < kReady) name_forget();
    if (now == kLeaves) g_leaving = g_leaving ? std::max(g_leaving - 1, 1) : kFadeFrames;
    if (now != kReady) return 0;
    g_leaving = 0;
    g_frames = std::min(g_frames + 1, int(kFadeFrames));
    if (rd32(object + kMode)) {  // « Ce texte ne peut être utilisé »: said beside the name
        const std::vector<uint8_t> name = name_bytes();
        g_refused.assign(name.begin(), name.end());
        return kA;
    }
    if (rd32(object + kNextMode)) return 0;
    float columns = 0;
    const std::vector<NameKey> keys = keys_of(object, columns);
    const int cursor = cursor_in(object, keys);
    if (cursor < 0) return in.pressed;
    const auto put = [&](int key) {
        const NameKey& k = keys[size_t(key)];
        game(kPutCursor, {object, uint32_t(k.game_key), object + kCursor});
        if (k.kind == NameKeyKind::Ok) wr32(object + kCursor, kOnOk);
    };
    const auto ok = [&] {
        for (int i = 0; i < int(keys.size()); i++)
            if (keys[size_t(i)].kind == NameKeyKind::Ok) put(i);
        return uint16_t(kA);
    };
    const auto capitals = [&] {  // one, all, none
        const bool one = rd8(object + kShift), all = rd8(object + kCapitals);
        wr8(object + kShift, !one && !all);
        wr8(object + kCapitals, one);
        game(kDrawKeys, {object});
        sound(game, kSoundLetter);
        return uint16_t(0);
    };
    if (in.area >= kTeamType) {
        type(game, object, char32_t(in.area - kTeamType));
        return 0;
    }
    if (in.area >= kNameKey && in.area < kNameKey + int(keys.size())) {
        if (keys[size_t(in.area - kNameKey)].kind == NameKeyKind::Capitals) return capitals();
        put(in.area - kNameKey);
        return kA;
    }
    if (in.area == kNameOk || in.pressed & kStart) return ok();
    if (in.area == kNameErase || in.pressed & kX) return kB;  // the scene's own
    if (in.area == kNameBack || in.pressed & kB) {
        if (rd32(kName + kUse) == kForNewTeam) return 0;
        wr32(object + kCursor, kOnBack);
        return kA;
    }
    if (in.area == kNameCapitals || in.pressed & kY) return rd32(object + kKeyboard) ? uint16_t(0) : capitals();
    const int dx = in.repeated & kRight ? 1 : in.repeated & kLeft ? -1 : 0;
    const int dy = in.repeated & kDown ? 1 : in.repeated & kUp ? -1 : 0;
    if (dx || dy) {
        put(next_key(keys, cursor, dy ? 0 : dx, dy));
        sound(game, kSoundMove);
        return 0;
    }
    if (!(in.pressed & kA)) return 0;
    if (keys[size_t(cursor)].kind == NameKeyKind::Capitals) return capitals();
    put(cursor);
    return kA;
}

bool native_name_view(NameView& v) {
    if (!native_name_open()) return false;
    v = {};
    v.theme = theme_on();
    v.dark = 1;
    const uint32_t object = scene_object(), now = object ? rd32(object + kState) : 0;
    if (now < kReady || !g_frames) return true;
    v.ready = true;
    v.dark = darkness(g_frames, g_leaving);
    const uint32_t use = rd32(kName + kUse);
    v.use = use == kForSearch ? NameUse::Text : use == kForTeam || use == kForNewTeam ? NameUse::Team : NameUse::Player;
    v.can_leave = use != kForNewTeam;
    v.most = kMost;
    const std::vector<uint8_t> name = name_bytes();
    for (size_t i = 0; i < name.size();) {
        const size_t size = two_bytes(name[i]) && i + 1 < name.size() ? 2 : 1;
        v.letters.push_back(in_window(uint16_t(name[i] | (size == 2 ? name[i + 1] << 8 : 0))));
        i += size;
    }
    v.refused = !name.empty() && g_refused == std::string(name.begin(), name.end());
    v.capitals = rd8(object + kCapitals), v.one_capital = rd8(object + kShift), v.accents = rd32(object + kKeyboard) == 1;
    v.keys = keys_of(object, v.columns);
    v.cursor = cursor_in(object, v.keys);
    return true;
}

#else

bool native_name_view(NameView&) { return false; }
bool native_name_open() { return false; }

#endif

}  // namespace ntr
