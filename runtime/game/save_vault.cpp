#include "../game/save_vault.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <optional>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include <ntr/common.h>
#include <ntr/module_abi.h>  // NTR_ENGINE_VERSION

namespace ntr::game {

namespace fs = std::filesystem;

namespace {

fs::path with_suffix(fs::path path, const char* suffix) {
    path += suffix;
    return path;
}

bool is_file(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

// The whole file; nothing when it is not there or cannot be read.
std::optional<std::string> read_file(const fs::path& path) {
    if (!is_file(path)) return std::nullopt;
    FILE* in = open_file(path, "rb");
    if (!in) return std::nullopt;
    std::string bytes;
    char buffer[16384];
    size_t got = 0;
    while ((got = std::fread(buffer, 1, sizeof buffer, in)) > 0) bytes.append(buffer, got);
    const bool ok = std::ferror(in) == 0;
    std::fclose(in);
    if (!ok) return std::nullopt;
    return bytes;
}

// Written to <path>.tmp, handed to the disk, then renamed over `path`: a crash or a power cut
// leaves the old file or the new one, never a part of it.
bool write_file(const fs::path& path, const void* data, size_t size, std::string& error) {
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    const fs::path tmp = with_suffix(path, ".tmp");
    FILE* out = open_file(tmp, "wb");
    bool ok = out != nullptr;
    if (out) {
        ok = std::fwrite(data, 1, size, out) == size;
        ok = std::fflush(out) == 0 && ok;
#ifdef _WIN32
        ok = _commit(_fileno(out)) == 0 && ok;
#else
        ok = fsync(fileno(out)) == 0 && ok;
#endif
        ok = std::fclose(out) == 0 && ok;
    }
    if (ok) {
        fs::rename(tmp, path, ec);
        if (!ec) return true;
    }
    error = "could not write " + utf8_string(path) + (ec ? ": " + ec.message() : "");
    fs::remove(tmp, ec);
    return false;
}

Image to_image(const std::string& bytes) {
    // A file of another emulator can be longer (.dsv): the chip is its first 64 KiB.
    return Image(bytes.begin(), bytes.begin() + std::ptrdiff_t(std::min(bytes.size(), kImageSize)));
}

std::string now(const char* format) {
    const std::time_t when = std::time(nullptr);
    std::tm t{};
#ifdef _WIN32
    gmtime_s(&t, &when);
#else
    gmtime_r(&when, &t);
#endif
    char text[40];
    std::strftime(text, sizeof text, format, &t);
    return text;
}

}  // namespace

const char* source_name(SaveVault::Source source) {
    switch (source) {
        case SaveVault::Source::None: return "new game";
        case SaveVault::Source::Ours: return "our file";
        case SaveVault::Source::Import: return "taken from the .sav";
        case SaveVault::Source::Finished: return "our file, the .sav written again";
        case SaveVault::Source::Repaired: return "a good copy";
    }
    return "";
}

SaveVault::SaveVault(fs::path sav) : sav_(std::move(sav)) {
    ours_ = sav_;
    if (ours_.extension() == ".sav") ours_.replace_extension(".iesave");
    else ours_ += ".iesave";
    part_ = with_suffix(ours_, ".part");
}

fs::path SaveVault::history_dir() const { return sav_.parent_path() / "history" / sav_.filename(); }

bool SaveVault::write_ours(const Image& image, const SaveInfo& info, std::string& error) {
    const std::string text = encode(image, info);
    // What was written must read back as the same save: checked before the old file is replaced.
    const Decoded back = decode(text);
    if (back.status != DecodeStatus::Ok || back.image != image) {
        error = "the save does not read back: " + back.error;
        return false;
    }
    return write_file(ours_, text.data(), text.size(), error);
}

bool SaveVault::write_sav(const Image& image, std::string& error) {
    return write_file(sav_, image.data(), image.size(), error);
}

void SaveVault::set_aside(const fs::path& file, const char* why, std::vector<std::string>& notes) {
    const std::optional<std::string> bytes = read_file(file);
    if (!bytes) return;
    const std::string stem = std::string(why) + "-" + now("%Y%m%d-%H%M%S");
    fs::path to;
    for (int n = 1; n < 1000; n++) {
        to = history_dir() / (stem + (n > 1 ? "-" + std::to_string(n) : "") + utf8_string(file.extension()));
        if (!is_file(to)) break;
        if (read_file(to) == bytes) return;  // the same thing is kept already
    }
    std::string error;
    if (write_file(to, bytes->data(), bytes->size(), error)) {
        notes.push_back(utf8_string(file.filename()) + " kept as history/" + utf8_string(sav_.filename()) + "/" +
                        utf8_string(to.filename()));
    } else {
        notes.push_back(error);
    }
}

// The newest copy of the history that still reads, set-aside files left out.
bool SaveVault::newest_copy(Image& image, std::string& name) const {
    std::vector<fs::path> copies;
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(history_dir(), ec)) {
        const std::string file = utf8_string(entry.path().filename());
        if (!file.empty() && file[0] >= '0' && file[0] <= '9') copies.push_back(entry.path());
    }
    std::sort(copies.begin(), copies.end());
    for (auto it = copies.rbegin(); it != copies.rend(); ++it) {
        const std::optional<std::string> bytes = read_file(*it);
        if (!bytes) continue;
        Image found;
        if (it->extension() == ".iesave") found = decode(*bytes).status == DecodeStatus::Ok ? decode(*bytes).image : Image();
        else if (it->extension() == ".sav") found = to_image(*bytes);
        if (found.size() != kImageSize || image_health(found) == Health::Broken) continue;
        image = std::move(found);
        name = utf8_string(it->filename());
        return true;
    }
    return false;
}

SaveVault::Opened SaveVault::open() {
    Opened out;
    std::string error;
    const std::optional<std::string> sav_bytes = read_file(sav_);
    const std::optional<std::string> our_bytes = read_file(ours_);
    const std::optional<std::string> part = read_file(part_);

    const Image sav = sav_bytes ? to_image(*sav_bytes) : Image();
    const bool sav_whole = sav.size() == kImageSize;
    const Decoded ours = our_bytes ? decode(*our_bytes) : Decoded();
    const bool ours_good = our_bytes && ours.status == DecodeStatus::Ok;
    if (our_bytes && !ours_good) out.notes.push_back(utf8_string(ours_.filename()) + ": " + ours.error);
    const bool cut_commit = ours_good && part && *part == std::to_string(image_checksum(ours.image));

    const auto take = [&](Source source, const Image& image) {
        out.source = source;
        out.image = image;
    };
    if (ours_good && sav_whole && ours.image == sav) {
        take(Source::Ours, sav);
    } else if (cut_commit) {
        take(Source::Finished, ours.image);
    } else if (!sav_bytes) {
        // No .sav: the game was removed (or never made).
        if (our_bytes) {
            set_aside(ours_, "removed", out.notes);
            std::error_code ec;
            fs::remove(ours_, ec);
        }
    } else if (sav_whole && (image_health(sav) != Health::Broken || !ours_good || image_health(ours.image) == Health::Broken)) {
        // Whatever the .sav holds is the player's choice; a broken one is only refused when there
        // is better, and the game itself decides what to do with it.
        Image better;
        std::string name;
        if (image_health(sav) == Health::Broken && newest_copy(better, name)) {
            set_aside(sav_, "damaged", out.notes);
            out.notes.push_back("the .sav is damaged: taken back from history/" + name);
            take(Source::Repaired, better);
        } else {
            take(Source::Import, sav);
        }
        if (our_bytes) set_aside(ours_, ours_good ? "replaced" : "damaged", out.notes);
    } else if (ours_good) {
        set_aside(sav_, "damaged", out.notes);
        out.notes.push_back("the .sav is damaged: taken back from " + utf8_string(ours_.filename()));
        take(Source::Repaired, ours.image);
    } else {
        // The .sav is cut and our file is not there or not right.
        set_aside(sav_, "damaged", out.notes);
        if (our_bytes) set_aside(ours_, "damaged", out.notes);
        Image better;
        std::string name;
        if (newest_copy(better, name)) {
            out.notes.push_back("the .sav is damaged: taken back from history/" + name);
            take(Source::Repaired, better);
        } else {
            out.notes.push_back("the .sav is damaged and there is no copy: new game");
        }
    }

    if (out.source != Source::None && out.source != Source::Ours) {
        SaveInfo info = ours.info;
        if (out.source == Source::Import || out.source == Source::Repaired) {
            info = {now("%Y-%m-%dT%H:%M:%SZ"), out.source == Source::Import ? "import" : "repair", NTR_ENGINE_VERSION};
        }
        // Finished: only the .sav is missing.
        if (out.source != Source::Finished && !write_ours(out.image, info, error)) out.notes.push_back(error);
        if (!(sav_whole && sav == out.image) && !write_sav(out.image, error)) out.notes.push_back(error);
    }
    if (part && (out.source != Source::Finished || error.empty())) {
        std::error_code ec;
        fs::remove(part_, ec);
    }
    return out;
}

bool SaveVault::commit(const Image& image, const SaveInfo& info, std::string& error) {
    error.clear();
    const std::string mark = std::to_string(image_checksum(image));
    // 1. the note that a commit of this content began, 2. our file, 3. the export, 4. the note goes.
    // Cut after 1: the note names a file that is not there yet, the old save stays. Cut after 2:
    // open() sees the note and finishes the export.
    if (!write_file(part_, mark.data(), mark.size(), error)) return false;
    std::error_code ec;
    if (!write_ours(image, info, error)) {
        // Still keep the save: the .sav alone holds everything too.
        std::string second;
        fs::remove(part_, ec);
        if (!write_sav(image, second)) error += "; " + second;
        return false;
    }
    if (!write_sav(image, error)) return true;  // the note stays: finished at the next start
    fs::remove(part_, ec);
    return true;
}

std::vector<std::string> SaveVault::keep_copy(const std::string& name, size_t keep, std::string& error) {
    const fs::path dir = history_dir();
    if (keep > 0) {
        if (const std::optional<std::string> bytes = read_file(ours_)) {
            write_file(dir / (name + ".iesave"), bytes->data(), bytes->size(), error);
        }
    }
    // The dated copies only ("20261222-143005-2"): what was set aside stays.
    std::vector<std::string> copies;
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(dir, ec)) {
        const std::string file = utf8_string(entry.path().filename());
        const std::string kind = utf8_string(entry.path().extension());
        if (file[0] >= '0' && file[0] <= '9' && (kind == ".iesave" || kind == ".sav")) copies.push_back(file);
    }
    std::sort(copies.begin(), copies.end(), [](const std::string& a, const std::string& b) {
        const std::string sa = a.substr(0, 15), sb = b.substr(0, 15);  // the date, then the number
        if (sa != sb) return sa < sb;
        return std::strtoul(a.c_str() + std::min<size_t>(16, a.size()), nullptr, 10) <
               std::strtoul(b.c_str() + std::min<size_t>(16, b.size()), nullptr, 10);
    });
    while (copies.size() > keep) {
        fs::remove(dir / copies.front(), ec);
        copies.erase(copies.begin());
    }
    return copies;
}

}  // namespace ntr::game
