// Unit tests for runtime/src/save_store.cpp (native saves): the transaction around the game's
// save routine, the history of complete saves and its index.json. Synthetic data only.
#include "save_store.h"

#include <ntr/common.h>
#include <ntr/json.h>
#include <ntr/savedata.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace ntr;

namespace ntr {
std::string utf8_string(const std::filesystem::path& path) { return path.string(); }
}  // namespace ntr

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    g_failures++;
}

void store32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
    p[2] = uint8_t(v >> 16);
    p[3] = uint8_t(v >> 24);
}

// An IE1 European save with one slot: chapter 4, level 12, 9 members, team "RAIMON".
std::vector<uint8_t> ie1_save() {
    std::vector<uint8_t> data(kSaveDataSize, 0xFF);
    std::memset(data.data(), 0, 0x40);
    std::memcpy(data.data() + 4, "INAZUMA_11_EU", 13);
    std::memcpy(data.data() + 0x14, "YEEF", 4);
    store32(data.data() + 0x18, 0x19150A04u);
    store32(data.data() + 0x1C, 0x40);
    data[0x24] = 1;
    uint8_t* block = data.data() + 0x40;
    std::memset(block, 0, 0x80);
    store32(block + 0x10, 3600 * 60);  // one hour
    block[0x14] = 4;
    block[0x15] = 12;
    block[0x17] = 9;
    std::memcpy(block + 0x34, "RAIMON", 6);
    store32(block, crc32_bytes(block + 4, 0x7C));
    store32(data.data(), crc32_bytes(data.data() + 4, 0x3C));
    return data;
}

std::vector<uint8_t> read_all(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

using Frame = SaveTransaction::Frame;

void test_transaction() {
    SaveTransaction t;
    check(t.write(), "a write with no save routine open goes to the file at once");
    t.end();  // an end without a begin (resumed from a savestate) is ignored
    check(!t.open(), "nothing open after a stray end");
    check(t.frame() == Frame::Nothing, "no commit without a save");

    // Our own save: everything was written when the routine returned, no frame to wait for.
    t.begin();
    check(!t.finish(), "not over inside the routine");
    check(!t.write(), "the buffer handed over waits");
    t.begin();
    t.end();
    check(!t.finish(), "nested: the outer routine still runs");
    t.end();
    check(t.finish(), "complete as soon as the routine returned");
    check(!t.open() && !t.pending() && !t.finish(), "and only once");
    check(t.frame() == Frame::Nothing, "nothing left for the frame");
    t.begin();
    t.end();
    check(!t.finish(), "a refused save writes nothing");
    check(t.commits() == 1, "one commit");
    t = SaveTransaction();

    // The routine writes and returns; the save is complete at the end of the frame.
    t.begin();
    check(t.open(), "begin opens the save");
    check(!t.write(), "a write inside the routine waits");
    check(t.pending(), "writes are pending");
    t.end();
    check(t.open(), "returned with writes: still open until a frame without writes");
    check(t.frame() == Frame::Nothing, "the frame of the writes does not commit");
    check(t.frame() == Frame::Commit, "the next frame without writes commits");
    check(!t.open() && !t.pending(), "nothing open after the commit");
    check(t.commits() == 1, "one commit");

    // IE1: the routine returns before the CARD thread wrote the last pages.
    t.begin();
    t.write();
    t.end();
    check(!t.write(), "a write after the routine returned still waits");
    check(t.frame() == Frame::Nothing, "pages written this frame: not yet");
    check(!t.write(), "pages of the next frame wait too");
    check(t.frame() == Frame::Nothing, "still writing: not yet");
    check(t.frame() == Frame::Commit, "a quiet frame: the whole save commits");
    check(t.commits() == 2, "two commits");
    check(t.write(), "after the commit, writes go to the file again");
    check(t.frame() == Frame::Nothing, "a plain write is no commit");

    t.begin();
    t.end();
    check(!t.open(), "a routine that wrote nothing leaves nothing open");
    check(t.frame() == Frame::Nothing, "and commits nothing");

    // Nested routines (SaveFile_Update inside SaveFile_Write): one commit.
    t.begin();
    t.begin();
    t.write();
    t.end();
    check(t.frame() == Frame::Nothing, "the inner routine does not commit");
    check(t.frame() == Frame::Nothing, "not while the outer routine runs");
    t.end();
    check(t.frame() == Frame::Commit, "the outer routine returned: commit");
    check(t.commits() == 3, "three commits");

    // A routine that never returns is written after kMaxOpenFrames frames.
    t.begin();
    t.write();
    Frame result = Frame::Nothing;
    for (uint32_t f = 0; f < SaveTransaction::kMaxOpenFrames && result == Frame::Nothing; f++) result = t.frame();
    check(result == Frame::Forced, "a save left open too long is forced to the file");
    check(t.commits() == 4, "the forced write counts as a commit");
    t.end();
    check(t.frame() == Frame::Nothing, "the late end has nothing more to commit");

    // A savestate loaded in the middle of a save.
    t.begin();
    t.write();
    t.reset();
    check(!t.open() && !t.pending(), "reset forgets the open save");
    check(t.write(), "after reset, writes go to the file again");
}

void test_names() {
    SaveCommit c{SaveCommitKind::Game, 2, 1797949805};  // 2026-12-22T14:30:05Z
    check(save_history_name(c) == "20261222-143005-2.sav", "history name");
    check(save_history_dir(fs::path("saves") / "ie1.sav") == fs::path("saves") / "history" / "ie1.sav",
          "history folder");
    check(std::strcmp(save_commit_kind_name(SaveCommitKind::Update), "update") == 0, "kind name");
}

void test_index_json() {
    const std::vector<uint8_t> data = ie1_save();
    SaveCommit c{SaveCommitKind::Game, 1, 1797949805};
    const std::string text = save_index_json(data, c, "ie1.sav", {"a.sav", "b.sav"});
    Json root;
    std::string error;
    check(json_parse(text, root, error), "index.json parses");
    check(root.get("format").as_number() == 1, "format 1");
    check(root.get("save").as_string() == "ie1.sav", "save name");
    check(root.get("game_code").as_string() == "YEEF", "game code");
    check(root.get("bytes").as_number() == double(kSaveDataSize), "size");
    char crc[16];
    std::snprintf(crc, sizeof crc, "%08x", crc32_bytes(data.data(), data.size()));
    check(root.get("crc32").as_string() == crc, "crc32 of the whole image");
    check(root.get("last_commit").get("kind").as_string() == "game", "commit kind");
    check(root.get("last_commit").get("saved_at").as_string() == "2026-12-22T14:30:05Z", "commit time");
    const Json& s = root.get("summary");
    check(s.get("valid").as_bool() && !s.get("empty").as_bool(true), "summary valid");
    check(s.get("chapter").as_number() == 4, "chapter");
    check(s.get("level").as_number() == 12, "level");
    check(s.get("members").as_number() == 9, "members");
    check(s.get("play_seconds").as_number() == 3600, "play time");
    check(s.get("team").as_string() == "RAIMON", "team");
    check(root.get("history").items().size() == 2, "history list");
    check(text.find("user") == std::string::npos, "the player's name stays out of the index");

    const std::vector<uint8_t> blank(kSaveDataSize, 0xFF);
    Json blank_root;
    check(json_parse(save_index_json(blank, c, "x.sav", {}), blank_root, error), "blank index parses");
    check(blank_root.get("summary").get("empty").as_bool(false), "a blank chip is an empty save");
}

void test_store(const fs::path& work) {
    const fs::path save = work / "saves" / "ie1.sav";
    fs::create_directories(save.parent_path());
    std::vector<uint8_t> data = ie1_save();
    const fs::path dir = save_history_dir(save);

    // Five commits, two in the same second; three kept.
    const int64_t t0 = 1797949805;
    const int64_t times[] = {t0, t0 + 10, t0 + 10, t0 + 20, t0 + 30};
    for (int i = 0; i < 5; i++) {
        data[0x2000] = uint8_t(i);
        SaveCommit c{i == 4 ? SaveCommitKind::Update : SaveCommitKind::Game, uint64_t(i + 1), times[i]};
        check(save_store_commit(save, data, c, 3).empty(), "commit written");
    }
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() == ".sav") names.push_back(e.path().filename().string());
    }
    check(names.size() == 3, "three copies kept");
    check(!fs::exists(dir / "20261222-143005-1.sav"), "the oldest copy is gone");
    check(fs::exists(dir / "20261222-143015-3.sav"), "same second: the later commit is kept");
    check(!fs::exists(dir / "20261222-143015-2.sav"), "same second: the earlier commit went first");
    const std::vector<uint8_t> newest = read_all(dir / "20261222-143035-5.sav");
    check(newest == data, "a copy is the chip image, byte for byte");

    Json root;
    std::string error;
    const std::vector<uint8_t> index = read_all(dir / "index.json");
    check(json_parse(std::string(index.begin(), index.end()), root, error), "index.json on disk parses");
    check(root.get("last_commit").get("kind").as_string() == "update", "index describes the last commit");
    check(root.get("history").items().size() == 3, "index lists the copies");
    check(root.get("history").items().back().as_string() == "20261222-143035-5.sav", "newest copy last");
    check(!fs::exists(dir / "index.json.tmp"), "no temporary file left");

    // keep = 0: no copy, the index still describes the save.
    const fs::path other = work / "saves" / "ie2.sav";
    check(save_store_commit(other, data, SaveCommit{SaveCommitKind::Game, 1, t0}, 0).empty(), "commit without history");
    check(fs::exists(save_history_dir(other) / "index.json"), "index without history");
}

void test_keep_setting() {
#ifdef _WIN32
    _putenv_s("NTR_SAVE_HISTORY", "");
    check(save_history_keep() == 3, "3 copies by default");
    _putenv_s("NTR_SAVE_HISTORY", "0");
    check(save_history_keep() == 0, "0 turns the history off");
    _putenv_s("NTR_SAVE_HISTORY", "500");
    check(save_history_keep() == 100, "at most 100 copies");
#else
    unsetenv("NTR_SAVE_HISTORY");
    check(save_history_keep() == 3, "3 copies by default");
    setenv("NTR_SAVE_HISTORY", "0", 1);
    check(save_history_keep() == 0, "0 turns the history off");
    setenv("NTR_SAVE_HISTORY", "500", 1);
    check(save_history_keep() == 100, "at most 100 copies");
    setenv("NTR_SAVE_HISTORY", "x", 1);
    check(save_history_keep() == 3, "not a number: the default");
#endif
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: save_store_test <empty work folder>\n");
        return 2;
    }
    test_transaction();
    test_names();
    test_index_json();
    test_store(argv[1]);
    test_keep_setting();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
