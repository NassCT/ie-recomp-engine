// Native saves (save_store.h): the commit of one complete save, its history and its index.
#include "save_store.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <system_error>

#include <ntr/common.h>
#include <ntr/json.h>
#include <ntr/savedata.h>

namespace ntr {

namespace fs = std::filesystem;

void SaveTransaction::begin() {
    if (depth_++ == 0 && !settling_) {
        wrote_ = false;
        open_frames_ = 0;
    }
}

void SaveTransaction::end() {
    if (depth_ == 0) return;  // a routine resumed from a savestate taken inside it
    if (--depth_ == 0 && wrote_) settling_ = true;
}

bool SaveTransaction::write() {
    if (!open()) return true;
    wrote_ = true;
    wrote_this_frame_ = true;
    return false;
}

SaveTransaction::Frame SaveTransaction::frame() {
    const bool wrote_now = wrote_this_frame_;
    wrote_this_frame_ = false;
    if (!wrote_) {
        if (depth_ == 0) settling_ = false;
        return Frame::Nothing;
    }
    if (settling_ && depth_ == 0 && !wrote_now) {
        settling_ = false;
        wrote_ = false;
        open_frames_ = 0;
        commits_++;
        return Frame::Commit;
    }
    if (++open_frames_ < kMaxOpenFrames) return Frame::Nothing;
    settling_ = false;
    wrote_ = false;
    open_frames_ = 0;
    commits_++;
    return Frame::Forced;
}

bool SaveTransaction::finish() {
    if (depth_ > 0 || !wrote_) return false;
    reset();
    ++commits_;
    return true;
}

void SaveTransaction::reset() {
    depth_ = 0;
    wrote_ = false;
    wrote_this_frame_ = false;
    settling_ = false;
    open_frames_ = 0;
}

const char* save_commit_kind_name(SaveCommitKind kind) {
    switch (kind) {
        case SaveCommitKind::Game: return "game";
        case SaveCommitKind::Update: return "update";
        case SaveCommitKind::Forced: return "forced";
    }
    return "game";
}

fs::path save_history_dir(const fs::path& save_file) {
    return save_file.parent_path() / "history" / save_file.filename();
}

namespace {

bool utc_time(int64_t seconds, std::tm& out) {
    const std::time_t when = std::time_t(seconds);
#ifdef _WIN32
    return gmtime_s(&out, &when) == 0;
#else
    return gmtime_r(&when, &out) != nullptr;
#endif
}

std::string iso_time(int64_t seconds) {
    std::tm t{};
    if (!utc_time(seconds, t)) return "";
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &t);
    return text;
}

bool printable_ascii(const char* text) {
    for (const char* p = text; *p; ++p) {
        if (*p < 0x20 || *p > 0x7E) return false;
    }
    return true;
}

// Written to `file.tmp` first, then renamed over `file`.
bool write_atomic(const fs::path& file, const std::string& bytes, std::string& error) {
    fs::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        out.flush();
        if (!out) {
            error = "could not write " + utf8_string(tmp);
            std::error_code ec;
            fs::remove(tmp, ec);
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, file, ec);
    if (ec) {
        error = "could not rename " + utf8_string(tmp) + ": " + ec.message();
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

}  // namespace

std::string save_history_name(const SaveCommit& commit) {
    std::tm t{};
    char stamp[32] = "00000000-000000";
    if (utc_time(commit.unix_seconds, t)) std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &t);
    return std::string(stamp) + "-" + std::to_string(commit.number) + ".sav";
}

std::string save_index_json(const std::vector<uint8_t>& data, const SaveCommit& commit, const std::string& save_name,
                            const std::vector<std::string>& history) {
    Json root = Json::object();
    root.set("format", 1);
    root.set("save", save_name);
    root.set("bytes", int(data.size()));
    char crc[16];
    std::snprintf(crc, sizeof crc, "%08x", crc32_bytes(data.data(), data.size()));
    root.set("crc32", std::string(crc));
    if (data.size() >= 0x18) {
        // The game code the save was made by (IE1/IE2: "YEEF", "BEEF"...).
        std::string code(reinterpret_cast<const char*>(data.data() + 0x14), 4);
        if (printable_ascii(code.c_str())) root.set("game_code", code);
    }

    Json last = Json::object();
    last.set("kind", save_commit_kind_name(commit.kind));
    last.set("session_commit", double(commit.number));
    last.set("saved_at", iso_time(commit.unix_seconds));
    root.set("last_commit", last);

    const SaveSummary summary = read_save_data(data.data(), data.size());
    Json shown = Json::object();
    shown.set("valid", summary.valid);
    shown.set("empty", summary.empty);
    if (summary.valid && !summary.empty && !summary.unknown) {
        shown.set("chapter", summary.chapter);
        shown.set("finished", summary.finished);
        shown.set("level", summary.level);
        shown.set("members", summary.members);
        shown.set("play_seconds", double(summary.play_frames / 60));
        if (summary.team[0] != 0 && printable_ascii(summary.team)) shown.set("team", std::string(summary.team));
    }
    root.set("summary", shown);

    Json list = Json::array();
    for (const std::string& name : history) list.push(name);
    root.set("history", list);
    return json_write(root);
}

std::string save_store_commit(const fs::path& save_file, const std::vector<uint8_t>& data, const SaveCommit& commit,
                              size_t keep) {
    const fs::path dir = save_history_dir(save_file);
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return "could not create " + utf8_string(dir) + ": " + ec.message();

    std::string error;
    if (keep > 0) {
        const std::string bytes(data.begin(), data.end());
        if (!write_atomic(dir / save_history_name(commit), bytes, error)) return error;
    }

    // The copies, oldest first; only the `keep` newest stay.
    std::vector<std::string> copies;
    for (fs::directory_iterator at(dir, ec), end; !ec && at != end; at.increment(ec)) {  // ++ would throw on a disk error
        const fs::directory_entry& entry = *at;
        const fs::path& p = entry.path();
        if (entry.is_regular_file(ec) && p.extension() == ".sav") copies.push_back(utf8_string(p.filename()));
    }
    std::sort(copies.begin(), copies.end(), [](const std::string& a, const std::string& b) {
        // Same second: the commit number decides (2 before 10).
        const std::string sa = a.substr(0, 15), sb = b.substr(0, 15);
        if (sa != sb) return sa < sb;
        return std::strtoull(a.c_str() + std::min<size_t>(16, a.size()), nullptr, 10) <
               std::strtoull(b.c_str() + std::min<size_t>(16, b.size()), nullptr, 10);
    });
    while (copies.size() > keep) {
        fs::remove(dir / copies.front(), ec);
        copies.erase(copies.begin());
    }

    return save_store_index(save_file, data, commit, copies);
}

std::string save_store_index(const fs::path& save_file, const std::vector<uint8_t>& data, const SaveCommit& commit,
                             const std::vector<std::string>& copies) {
    const fs::path dir = save_history_dir(save_file);
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::string error;
    const std::string index = save_index_json(data, commit, utf8_string(save_file.filename()), copies);
    if (!write_atomic(dir / "index.json", index, error)) return error;
    return {};
}

std::string save_time_text(int64_t unix_seconds) { return iso_time(unix_seconds); }

size_t save_history_keep() {
    const char* text = std::getenv("NTR_SAVE_HISTORY");
    if (!text || !*text) return 3;
    char* end = nullptr;
    const unsigned long value = std::strtoul(text, &end, 10);
    if (end == text) return 3;
    return size_t(std::min<unsigned long>(value, 100));
}

}  // namespace ntr
