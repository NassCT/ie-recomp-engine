// The player's save on disk: our own file (<name>.iesave, save_file.h) and, next to it, the .sav
// of a DS cartridge, kept as an export so that the launcher, the save editors, the cloud and any
// emulator go on working with it.
//
//   saves/ie1.sav            the export, byte for byte what a cartridge's chip would hold
//   saves/ie1.iesave         the save
//   saves/ie1.iesave.part    only between the two writes of one commit: the checksum of the new one
//                            and the fingerprint of the .sav it is about to replace
//   saves/history/ie1.sav/   the last complete saves (.iesave) and what was set aside
//
// Which one the game gets (open). Only the contents count, never the dates. The two normally hold
// the same thing. When they do not, the .sav was changed or replaced since the last save (the
// launcher's editor, an import, a copy put back, the cloud, an older kit, a file copied by the
// player), or it is all there is (every save made before this format): it is taken and our file
// follows. Two cases go the other way:
//   - a commit cut between the two writes: the .part names our file, and the .sav is still, byte
//     for byte, the one that commit was replacing. If anything touched it since, it is taken;
//   - a .sav that is cut or that the game could not read, while our file is right.
// A .sav that was removed is a game that was removed: a new game, the old file kept in the history.
// A .sav that is there but cannot be read (locked by another program) is never taken for that.
//
// Nothing is deleted without a copy: what is not used is set aside in the history folder (the last
// 20 files of each kind).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "save_file.h"

namespace ntr::game {

class SaveVault {
public:
    explicit SaveVault(std::filesystem::path sav);

    enum class Source {
        None,      // no save: a new game
        Ours,      // our file (and the .sav says the same)
        Import,    // the .sav, new to us
        Finished,  // our file, after a commit that was cut before the .sav was written
        Repaired,  // our file or the history, in place of a .sav or a file that is damaged
    };
    struct Opened {
        Source source = Source::None;
        Image image;                     // empty for Source::None
        std::vector<std::string> notes;  // for the log, in plain English
    };
    // Reads the save and puts the two files in step again.
    Opened open();

    // Writes a complete save. True when our file is safely written; `error` is set when that or
    // the export did not work.
    bool commit(const Image& image, const SaveInfo& info, std::string& error);

    // A copy of the save just written in the history: `name` without its extension; only the
    // `keep` newest copies stay. Returns the names of the copies, oldest first.
    std::vector<std::string> keep_copy(const std::string& name, size_t keep, std::string& error);

    const std::filesystem::path& sav_path() const { return sav_; }
    const std::filesystem::path& file_path() const { return ours_; }
    std::filesystem::path history_dir() const;

private:
    bool write_ours(const Image& image, const SaveInfo& info, std::string& error);
    bool write_sav(const Image& image, std::string& error);
    std::string sav_print();
    bool set_aside(const std::filesystem::path& file, const char* why, std::vector<std::string>& notes);
    bool newest_copy(Image& image, std::string& name) const;

    std::filesystem::path sav_, ours_, part_;
    bool unread_ = false;  // there at the start, but held by another program
    std::string print_;  // the .sav as it was last read or written here (sav_print)
};

const char* source_name(SaveVault::Source source);

}  // namespace ntr::game
