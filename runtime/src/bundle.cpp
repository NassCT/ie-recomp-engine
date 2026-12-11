// The game's files that come inside an Android app (roadmap 2.7.e): the data package made from
// the player's cartridge and the achievements, put by the launcher under assets/game/ of the
// APK. They are unpacked once into the app's own folder, where the game reads and writes
// everything else, and again only when the app was rebuilt with other files: the folder keeps
// a stamp of what it holds (.bundle). Plain zip reading (ModPackage), so the PC tests check it.
#include <algorithm>
#include <cstdio>
#include <system_error>

#include <ntr/bundle.h>
#include <ntr/common.h>
#include <ntr/package.h>

namespace ntr {

namespace fs = std::filesystem;

namespace {

constexpr char kPrefix[] = "assets/game/";
constexpr char kStampFile[] = ".bundle";

// The entries to unpack, and a stamp of them: their names, sizes and CRC-32s.
std::vector<const ModPackage::Entry*> bundled(const ModPackage& apk, std::string& stamp) {
    std::vector<const ModPackage::Entry*> out;
    for (const ModPackage::Entry& e : apk.entries()) {
        if (e.path.rfind(kPrefix, 0) == 0 && e.path.size() > sizeof kPrefix - 1) out.push_back(&e);
    }
    std::sort(out.begin(), out.end(), [](const auto* a, const auto* b) { return a->path < b->path; });
    uint64_t h = 0xCBF29CE484222325ull;
    auto mix = [&h](uint64_t v) {
        for (int i = 0; i < 8; i++) h = (h ^ uint8_t(v >> (i * 8))) * 0x100000001B3ull;
    };
    for (const auto* e : out) {
        for (char c : e->path) mix(uint8_t(c));
        mix(e->size);
        mix(e->crc);
    }
    char text[32];
    std::snprintf(text, sizeof text, "%016llx\n", (unsigned long long)h);
    stamp = text;
    return out;
}

std::string read_text(const fs::path& path) {
    std::string out;
    if (FILE* f = open_file(path, "rb")) {
        char buf[256];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
        std::fclose(f);
    }
    return out;
}

// Writes one entry to `to` (through a temporary file), reporting the bytes done.
bool unpack_one(const ModPackage& apk, const ModPackage::Entry& e, const fs::path& to,
                const std::function<void(uint64_t)>& done, std::string& error) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    fs::path partial = to;
    partial += ".tmp";
    FILE* out = open_file(partial, "wb");
    if (!out) {
        error = "cannot create " + utf8_string(partial);
        return false;
    }
    bool ok = true;
    if (const uint8_t* data = apk.direct(e)) {
        // Stored as is (the data package): copied in pieces, for the progress.
        constexpr uint64_t kPiece = uint64_t(8) << 20;
        for (uint64_t at = 0; ok && at < e.size; at += kPiece) {
            const size_t n = size_t(std::min(kPiece, e.size - at));
            ok = std::fwrite(data + at, 1, n, out) == n;
            done(n);
        }
        if (ok && crc32(data, size_t(e.size)) != e.crc) {
            ok = false;
            error = e.path + " is damaged in the app";
        }
    } else {
        std::vector<uint8_t> bytes;
        ok = apk.read(e, bytes, error) && std::fwrite(bytes.data(), 1, bytes.size(), out) == bytes.size();
        done(e.size);
    }
    ok = std::fclose(out) == 0 && ok;
    if (ok) {
        fs::remove(to, ec);
        fs::rename(partial, to, ec);
        ok = !ec;
    }
    if (!ok) {
        if (error.empty()) error = "cannot write " + utf8_string(to);
        fs::remove(partial, ec);
    }
    return ok;
}

}  // namespace

BundleResult unpack_bundle(const std::string& apk_path, const std::string& dir,
                           const std::function<void(double)>& progress, std::string& error) {
    ModPackage apk;
    if (!apk.open(apk_path, error)) return BundleResult::Failed;
    std::string stamp;
    const std::vector<const ModPackage::Entry*> files = bundled(apk, stamp);
    if (files.empty()) return BundleResult::Nothing;
    const fs::path root = fs_path(dir.empty() ? "." : dir);
    if (read_text(root / kStampFile) == stamp) return BundleResult::UpToDate;

    uint64_t total = 0, written = 0;
    for (const auto* e : files) total += e->size;
    const auto done = [&](uint64_t n) {
        written += n;
        if (progress && total) progress(double(written) / double(total));
    };
    NTR_LOG("[bundle] unpacking %zu files (%llu MiB) from the app into %s\n", files.size(),
            (unsigned long long)(total >> 20), utf8_string(root).c_str());
    std::error_code ec;
    fs::remove(root / kStampFile, ec);  // half unpacked: done again next time
    for (const auto* e : files) {
        const std::string relative = e->path.substr(sizeof kPrefix - 1);
        if (relative.find("..") != std::string::npos) continue;  // never outside the folder
        if (!unpack_one(apk, *e, root / fs_path(relative), done, error)) return BundleResult::Failed;
    }
    if (FILE* f = open_file(root / kStampFile, "wb")) {
        std::fwrite(stamp.data(), 1, stamp.size(), f);
        std::fclose(f);
    }
    return BundleResult::Unpacked;
}

}  // namespace ntr
