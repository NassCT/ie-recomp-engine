// The player's save on disk (runtime/game/save_vault.cpp): which of the two files the game gets,
// what a cut, a crash or a hand-made change leaves, and that nothing is lost on the way.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <ntr/common.h>

#include "../../../runtime/game/save_vault.h"

namespace ntr {
void log_printf(const char*, ...) {}
std::filesystem::path fs_path(const std::string& utf8) { return std::filesystem::path(utf8); }
std::string utf8_string(const std::filesystem::path& path) { return path.string(); }
FILE* open_file(const std::filesystem::path& path, const char* mode) { return std::fopen(path.string().c_str(), mode); }
}  // namespace ntr

using namespace ntr;
using namespace ntr::game;
namespace fs = std::filesystem;
using Source = SaveVault::Source;

namespace {

int g_failed = 0;
#define CHECK(x)                                        \
    do {                                                \
        if (!(x)) {                                     \
            std::printf("line %d: %s\n", __LINE__, #x); \
            g_failed++;                                 \
        }                                               \
    } while (0)

Image save_with(uint32_t money, const char* code = "YEEF") {
    const Cartridge* c = find_cartridge(code);
    Image image(kImageSize, 0xFF);
    std::fill(image.begin(), image.begin() + c->layout->data_end, uint8_t(0));
    std::strcpy(reinterpret_cast<char*>(&image[4]), "INAZUMA_11_EU");
    std::memcpy(&image[0x14], code, 4);
    store32(&image[0x18], 0x19150A04);
    store32(&image[0x1C], 0x40);
    image[0x24] = 1;
    store32(&image[0x4C], c->layout->data_end - 0x40);
    store32(&image[0x4D4], money);
    fix_checksums(image, *c->layout);
    return image;
}

void put(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc).write(bytes.data(), std::streamsize(bytes.size()));
}
void put(const fs::path& path, const Image& image) { put(path, std::string(image.begin(), image.end())); }

std::string get(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
Image image_of(const fs::path& path) {
    const std::string s = get(path);
    return Image(s.begin(), s.end());
}

// The fingerprint of a .sav in the note of a commit: FNV-1a 64 and the size.
std::string print_of(const Image& image) {
    uint64_t hash = 0xcbf29ce484222325u;
    for (const uint8_t b : image) hash = (hash ^ b) * 0x100000001b3u;
    char text[48];
    std::snprintf(text, sizeof text, "%016llx-%zu", static_cast<unsigned long long>(hash), image.size());
    return text;
}

std::string note_of(const Image& image, const std::string& replaced) {
    return std::to_string(image_checksum(image)) + " " + replaced;
}

struct Folder {
    fs::path root, sav, ours, history;
    explicit Folder(const fs::path& base, const char* name) : root(base / name) {
        fs::remove_all(root);
        fs::create_directories(root / "saves");
        sav = root / "saves" / "ie1.sav";
        ours = root / "saves" / "ie1.iesave";
        history = root / "saves" / "history" / "ie1.sav";
    }
    SaveVault::Opened open() const { return SaveVault(sav).open(); }
    bool commit(const Image& image) const {
        std::string error;
        const bool ok = SaveVault(sav).commit(image, {"2026-12-22T00:00:00Z", "game", ""}, error);
        if (!error.empty()) std::printf("  %s\n", error.c_str());
        return ok;
    }
    // A file of the history whose name starts with `why` and holds `bytes`.
    bool kept(const std::string& why, const std::string& bytes) const {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(history, ec)) {
            if (e.path().filename().string().rfind(why, 0) == 0 && get(e.path()) == bytes) return true;
        }
        return false;
    }
    // The two files hold `image`, and a second start changes nothing.
    void settled(const Image& image) const {
        CHECK(image_of(sav) == image);
        CHECK(decode(get(ours)).image == image);
        CHECK(!fs::exists(ours.string() + ".part"));
        const std::string before = get(ours);
        const SaveVault::Opened again = open();
        CHECK(again.source == Source::Ours && again.image == image && again.notes.empty());
        CHECK(get(ours) == before);
    }
};

void normal_life(const fs::path& base) {
    Folder f(base, "normal");
    CHECK(f.open().source == Source::None);
    CHECK(!fs::exists(f.ours) && !fs::exists(f.sav));  // a new game writes nothing
    CHECK(f.commit(save_with(10)));
    f.settled(save_with(10));
    CHECK(f.commit(save_with(20)));
    f.settled(save_with(20));
}

void old_sav_is_picked_up(const fs::path& base) {
    Folder f(base, "old");
    put(f.sav, save_with(30));
    const SaveVault::Opened o = f.open();
    CHECK(o.source == Source::Import && o.image == save_with(30));
    f.settled(save_with(30));
    CHECK(decode(get(f.ours)).info.saved_by == "import");
    // A longer file of another emulator, and another game's save.
    Folder d(base, "dsv");
    std::string longer(reinterpret_cast<const char*>(save_with(31).data()), kImageSize);
    longer += std::string(122, 'x');
    put(d.sav, longer);
    CHECK(d.open().image == save_with(31));
    CHECK(d.open().source == Source::Ours && get(d.sav) == longer);  // left as it is until the next save
    Folder o2(base, "other");
    Image other(kImageSize, 0x5A);
    put(o2.sav, other);
    CHECK(o2.open().image == other);
    o2.settled(other);
}

// The launcher's editor, the cloud, a file copied by the player: the .sav wins, ours is kept.
void changed_sav_wins(const fs::path& base) {
    Folder f(base, "changed");
    CHECK(f.commit(save_with(40)));
    const std::string before = get(f.ours);
    put(f.sav, save_with(41));
    const SaveVault::Opened o = f.open();
    CHECK(o.source == Source::Import && o.image == save_with(41));
    CHECK(f.kept("replaced", before));
    f.settled(save_with(41));
    // Even back to the save of before: that is what restoring a copy does.
    put(f.sav, save_with(40));
    CHECK(f.open().image == save_with(40));
    f.settled(save_with(40));
}

void removed_sav_is_a_new_game(const fs::path& base) {
    Folder f(base, "removed");
    CHECK(f.commit(save_with(50)));
    const std::string before = get(f.ours);
    fs::remove(f.sav);
    CHECK(f.open().source == Source::None);
    CHECK(!fs::exists(f.ours));
    CHECK(f.kept("removed", before));
}

// Every point where a commit can be cut: the game gets the old save or the new one, whole.
void cut_commits(const fs::path& base) {
    const Image before = save_with(60), after = save_with(61);
    const std::string note = note_of(after, print_of(before)), first = note_of(after, "none");
    const std::string ours_after = encode(after, {});
    {
        Folder f(base, "cut1");  // the note alone
        CHECK(f.commit(before));
        put(f.ours.string() + ".part", note);
        CHECK(f.open().image == before);
        f.settled(before);
    }
    {
        Folder f(base, "cut2");  // half of our file, still under its temporary name
        CHECK(f.commit(before));
        put(f.ours.string() + ".part", note);
        put(f.ours.string() + ".tmp", ours_after.substr(0, ours_after.size() / 2));
        CHECK(f.open().image == before);
        CHECK(f.commit(after));
        f.settled(after);
    }
    {
        Folder f(base, "cut3");  // our file is the new one, the .sav still the old one
        CHECK(f.commit(before));
        put(f.ours.string() + ".part", note);
        put(f.ours, ours_after);
        const SaveVault::Opened o = f.open();
        CHECK(o.source == Source::Finished && o.image == after);
        f.settled(after);
    }
    {
        Folder f(base, "cut4");  // the very first save, cut before its .sav
        put(f.ours.string() + ".part", first);
        put(f.ours, ours_after);
        CHECK(f.open().image == after);
        f.settled(after);
    }
    {
        Folder f(base, "cut5");  // only the note was left behind
        CHECK(f.commit(after));
        put(f.ours.string() + ".part", note);
        CHECK(f.open().source == Source::Ours);
        f.settled(after);
        // Later the player puts the older .sav back: no note left to say otherwise.
        put(f.sav, before);
        CHECK(f.open().image == before);
    }
}

// A commit was cut, and before the next start something else wrote the .sav: the launcher, an older
// kit, the player. The note must not bring our file back over it.
void cut_then_changed(const fs::path& base) {
    const Image before = save_with(62), after = save_with(63), chosen = save_with(64);
    const auto cut = [&](const Folder& f) {
        CHECK(f.commit(before));
        put(f.ours.string() + ".part", note_of(after, print_of(before)));
        put(f.ours, encode(after, {}));
    };
    {
        Folder f(base, "cut-changed");
        cut(f);
        put(f.sav, chosen);
        CHECK(f.open().source == Source::Import);
        CHECK(f.kept("replaced", encode(after, {})));
        f.settled(chosen);
    }
    {
        Folder f(base, "cut-removed");
        cut(f);
        fs::remove(f.sav);
        CHECK(f.open().source == Source::None);
        CHECK(f.kept("removed", encode(after, {})) && !fs::exists(f.ours.string() + ".part"));
    }
    {
        Folder f(base, "cut-first-changed");  // the very first save, and a .sav appears
        put(f.ours.string() + ".part", note_of(after, "none"));
        put(f.ours, encode(after, {}));
        put(f.sav, chosen);
        CHECK(f.open().image == chosen);
        f.settled(chosen);
    }
    {
        Folder f(base, "old-note");  // the note of the first test kits, without a fingerprint
        cut(f);
        put(f.ours.string() + ".part", std::to_string(image_checksum(after)));
        CHECK(f.open().image == before);
        CHECK(f.kept("replaced", encode(after, {})));
        f.settled(before);
    }
    {
        // An export that could not be written (the .sav is a folder here): the note stays.
        Folder f(base, "cut-real");
        CHECK(f.commit(before));
        fs::remove(f.sav);
        fs::create_directories(f.sav / "x");
        std::string error;
        CHECK(SaveVault(f.sav).commit(after, {}, error) && !error.empty());
        CHECK(fs::exists(f.ours.string() + ".part"));
        fs::remove_all(f.sav);
        CHECK(f.open().source == Source::Finished);
        f.settled(after);
    }
}

// The launcher takes a save whose match replay has a wrong sum: so do we.
void sav_the_launcher_accepts(const fs::path& base) {
    Folder f(base, "replay");
    CHECK(f.commit(save_with(65)));
    Image chosen = save_with(66);
    store32(&chosen[0x8C], 12345);  // the sum of the replay
    const SaveLayout& layout = *find_cartridge("YEEF")->layout;
    fix_checksums(chosen, layout);
    chosen[layout.data_end + 5] ^= 1;
    CHECK(image_health(chosen) == Health::Broken && image_usable(chosen));
    put(f.sav, chosen);
    CHECK(f.open().image == chosen);
    f.settled(chosen);
}

// The history belongs to the name: a damaged .sav without our file beside it is another save.
void history_of_another_save(const fs::path& base) {
    Folder f(base, "same-name");
    CHECK(f.commit(save_with(67)));
    std::string error;
    SaveVault(f.sav).keep_copy("20261222-100000-1", 3, error);
    fs::remove(f.ours);
    Image wrong = save_with(68);
    wrong[0x2000] ^= 1;
    put(f.sav, wrong);
    CHECK(f.open().image == wrong);
}

// The .sav is there but cannot be read at the start (its rights are taken away; an administrator reads it all the same:
// nothing to check then).
void held_at_the_start(const fs::path& base) {
    Folder f(base, "held");
    const Image old = save_with(90), fresh = save_with(91);
    put(f.sav, old);
    fs::permissions(f.sav, fs::perms::none);
    if (std::ifstream(f.sav, std::ios::binary)) {
        fs::permissions(f.sav, fs::perms::owner_all);
        return;
    }
    SaveVault vault(f.sav);
    CHECK(vault.open().source == SaveVault::Source::None);
    std::string error;
    CHECK(!vault.commit(fresh, {}, error));  // still held: refused, not written over
    CHECK(!error.empty());
    fs::permissions(f.sav, fs::perms::owner_all);
    CHECK(get(f.sav) == std::string(old.begin(), old.end()));
    CHECK(vault.commit(fresh, {}, error));
    CHECK(f.kept("unread", std::string(old.begin(), old.end())));
    CHECK(get(f.sav) == std::string(fresh.begin(), fresh.end()));
}

void set_aside_is_bounded(const fs::path& base) {
    Folder f(base, "bounded");
    for (int k = 0; k < 30; k++) {
        put(f.sav, save_with(200 + k));
        CHECK(f.open().image == save_with(200 + k));
    }
    size_t kept = 0;
    for (const auto& e : fs::directory_iterator(f.history)) kept += e.is_regular_file();
    CHECK(kept == 20);
}

void damaged_files(const fs::path& base) {
    const Image image = save_with(70);
    const std::string text = encode(image, {});
    const std::string sav(image.begin(), image.end());
    for (const size_t n : {size_t(0), size_t(1), text.size() / 3, text.size() - 3}) {
        Folder f(base, "ours-cut");
        CHECK(f.commit(image));
        const std::string half = get(f.ours).substr(0, n);
        put(f.ours, half);
        CHECK(f.open().image == image);  // the .sav is whole
        CHECK(f.kept("damaged", half));
        f.settled(image);
    }
    {
        Folder f(base, "ours-edited");
        CHECK(f.commit(image));
        std::string edited = get(f.ours);
        edited.replace(edited.find("\"money\": 70"), 11, "\"money\": 99");
        put(f.ours, edited);
        const SaveVault::Opened o = f.open();
        CHECK(o.image == image);
        CHECK(f.kept("damaged", edited));  // not used, not lost
        f.settled(image);
    }
    for (const size_t n : {size_t(0), size_t(100), kImageSize - 1}) {
        Folder f(base, "sav-cut");
        CHECK(f.commit(image));
        put(f.sav, sav.substr(0, n));
        const SaveVault::Opened o = f.open();
        CHECK(o.source == Source::Repaired && o.image == image);
        CHECK(f.kept("damaged", sav.substr(0, n)));
        f.settled(image);
    }
    {
        Folder f(base, "sav-flipped");
        CHECK(f.commit(image));
        Image wrong = image;
        wrong[0x2000] ^= 1;
        put(f.sav, wrong);
        CHECK(f.open().image == image);
        f.settled(image);
    }
    {
        Folder f(base, "both");  // both damaged: the newest good copy of the history
        SaveVault v(f.sav);
        std::string error;
        CHECK(f.commit(save_with(71)));
        v.keep_copy("20261222-100000-1", 3, error);
        CHECK(f.commit(save_with(72)));
        v.keep_copy("20261222-100000-2", 3, error);
        put(f.history / "20261222-100001-1.iesave", "cut");
        put(f.sav, sav.substr(0, 10));
        put(f.ours, "{");
        const SaveVault::Opened o = f.open();
        CHECK(o.source == Source::Repaired && o.image == save_with(72));
        f.settled(save_with(72));
    }
    {
        Folder f(base, "nothing-left");
        put(f.sav, sav.substr(0, 10));
        put(f.ours, "{");
        CHECK(f.open().source == Source::None);
        CHECK(f.kept("damaged", sav.substr(0, 10)) && f.kept("damaged", "{"));
    }
    {
        Folder f(base, "newer");  // written by a newer engine: its .sav is used, the file kept
        CHECK(f.commit(image));
        std::string newer = get(f.ours);
        newer.replace(newer.find("\"version\": 1"), 12, "\"version\": 7");
        put(f.ours, newer);
        CHECK(f.open().image == image);
        CHECK(f.kept("damaged", newer));
    }
    {
        Folder f(base, "only-broken");  // nothing better: the game decides, as on a DS
        Image wrong = image;
        wrong[0x2000] ^= 1;
        put(f.sav, wrong);
        CHECK(f.open().image == wrong);
    }
}

void history(const fs::path& base) {
    Folder f(base, "history");
    SaveVault v(f.sav);
    std::string error;
    put(f.history / "20261221-090000-1.sav", save_with(1));  // from before this format
    put(f.history / "replaced-20261221-090000.iesave", "kept");
    std::vector<std::string> copies;
    for (int k = 1; k <= 11; k++) {
        CHECK(f.commit(save_with(100 + k)));
        copies = v.keep_copy("20261222-100000-" + std::to_string(k), 3, error);
    }
    CHECK(error.empty());
    CHECK((copies == std::vector<std::string>{"20261222-100000-9.iesave", "20261222-100000-10.iesave",
                                              "20261222-100000-11.iesave"}));
    CHECK(decode(get(f.history / copies.back())).image == save_with(111));
    CHECK(fs::exists(f.history / "replaced-20261221-090000.iesave"));
    CHECK(!fs::exists(f.history / "20261221-090000-1.sav"));
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const fs::path base = argv[1];
    normal_life(base);
    old_sav_is_picked_up(base);
    changed_sav_wins(base);
    removed_sav_is_a_new_game(base);
    cut_commits(base);
    cut_then_changed(base);
    sav_the_launcher_accepts(base);
    history_of_another_save(base);
    held_at_the_start(base);
    set_aside_is_bounded(base);
    damaged_files(base);
    history(base);
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
