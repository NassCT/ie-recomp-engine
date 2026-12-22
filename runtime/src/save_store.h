// Native saves, the part around the chip (the save's own format: runtime/game/save_vault.h).
// The game's own save routine, not the save chip, decides when a save is done.
//
// On a DS the game writes one save as a burst of small writes to its EEPROM, spread over a
// few frames. The engine used to copy the chip to the save file at the end of every frame
// that had writes, so for a moment the file on disk held a half-written save (new header,
// old data): closing the game, a crash or a cloud upload at that moment kept a save whose
// checksums do not match, which the game then refuses.
//
// IE1 and IE2 save through two routines of their own engine (SaveFile_Write, the full save,
// and SaveFile_Update; config/<game>/hle.tsv). They are hooked (hle_save_commit): from the
// moment one starts, the chip's writes stay in memory, and once the save is complete (see
// SaveTransaction) it is committed at once. Each commit:
//   - rewrites the save file (still the raw 64 KiB chip image: the launcher, the save
//     editors, the cloud and older builds read it unchanged; nothing to convert or export);
//   - keeps a copy of the last complete saves in saves/history/<save name>/ (3 by default,
//     NTR_SAVE_HISTORY=n, 0 for none), each one a .sav of its own;
//   - writes saves/history/<save name>/index.json, the save described natively: when it was
//     made, by which routine, its checksum and what the save screen shows.
// Writes outside these routines (other games, IE3, the Japanese IE1) keep the frame-by-frame
// behaviour.
//
// SaveTransaction and the file helpers are free of the rest of the runtime, so they are
// tested on their own (tools/tests/cpp/save_store_test.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ntr {

// The open save of the game: begin() and end() bracket a save routine (they nest), write()
// is a chip write, frame() runs at the end of every frame. Pure state, no I/O.
//
// The routine can return before its last chip write: IE1's SaveFile_Write returns once the
// header and the first page are written, and the CARD library's own thread writes the other
// 124 pages afterwards (measured on YEEF, same frame). So the save is complete at the end of
// the first frame without a chip write after the routine returned; until then every write
// waits.
class SaveTransaction {
public:
    // A save that stays open this many frames (10 s) is written as it is: the routine never
    // came back (a savestate loaded in the middle of it, for example).
    static constexpr uint32_t kMaxOpenFrames = 600;

    enum class Frame { Nothing, Commit, Forced };

    void begin();
    void end();
    // A chip write. True when it goes to the file as before (no save open); false when it
    // waits for the commit.
    bool write();
    // At the end of each frame: Commit when the save is complete and goes to the file now,
    // Forced when it stayed open too long and is written anyway.
    Frame frame();
    // For a routine that wrote everything before it returned (our own save: no thread of the CARD
    // library): true when it wrote and is over, the save is complete now.
    bool finish();
    // Savestate loaded: whatever was open is forgotten.
    void reset();

    bool open() const { return depth_ > 0 || settling_; }
    bool pending() const { return wrote_; }  // writes waiting for the commit
    uint64_t commits() const { return commits_; }

private:
    int depth_ = 0;
    bool wrote_ = false;             // chip writes since the routine began
    bool wrote_this_frame_ = false;  // chip writes in the current frame
    bool settling_ = false;          // the routine returned; waiting for a frame without writes
    uint32_t open_frames_ = 0;
    uint64_t commits_ = 0;
};

// What a commit was made by.
enum class SaveCommitKind { Game, Update, Forced };
const char* save_commit_kind_name(SaveCommitKind kind);

struct SaveCommit {
    SaveCommitKind kind = SaveCommitKind::Game;
    uint64_t number = 0;          // commits of this session, from 1
    int64_t unix_seconds = 0;     // when it was made (UTC)
};

// saves/history/<file name of the save>/ (beside the save's own folder).
std::filesystem::path save_history_dir(const std::filesystem::path& save_file);

// "20261222-143005-2.sav": sorts by time, the commit number keeps two saves of one second apart.
std::string save_history_name(const SaveCommit& commit);

// index.json for one commit of `data` (the whole chip image).
std::string save_index_json(const std::vector<uint8_t>& data, const SaveCommit& commit, const std::string& save_name,
                            const std::vector<std::string>& history);

// Copies `data` into the history folder, keeps the `keep` newest copies and rewrites
// index.json. Errors are returned as text (empty when everything was written).
std::string save_store_commit(const std::filesystem::path& save_file, const std::vector<uint8_t>& data,
                              const SaveCommit& commit, size_t keep);

// index.json alone, for a history whose copies are kept elsewhere (runtime/game/save_vault.h).
std::string save_store_index(const std::filesystem::path& save_file, const std::vector<uint8_t>& data,
                             const SaveCommit& commit, const std::vector<std::string>& copies);

// "2026-12-22T14:30:05Z"
std::string save_time_text(int64_t unix_seconds);

// How many complete saves the history keeps: NTR_SAVE_HISTORY, else 3.
size_t save_history_keep();

}  // namespace ntr
