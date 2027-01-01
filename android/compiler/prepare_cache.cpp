#include "prepare_cache.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ntr/common.h>
#include <ntr/json.h>

namespace phone::cache {
namespace fs = std::filesystem;
namespace {

class Fd {
public:
    explicit Fd(int fd) : fd_(fd) {}
    ~Fd() { if (fd_ >= 0) ::close(fd_); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return fd_; }
private:
    int fd_;
};

bool is_hex(std::string_view text, size_t count) {
    return text.size() == count && std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

bool same_stat(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
           a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

std::optional<std::string> read_small(const fs::path& path, size_t limit = 4096) {
    Fd fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    struct stat before{}, after{};
    if (fd.get() < 0 || fstat(fd.get(), &before) || !S_ISREG(before.st_mode) ||
        before.st_size < 0 || uint64_t(before.st_size) > limit) return std::nullopt;
    std::string text(size_t(before.st_size), '\0');
    size_t at = 0;
    while (at < text.size()) {
        const ssize_t n = ::read(fd.get(), text.data() + at, text.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return std::nullopt;
        at += size_t(n);
    }
    struct stat named{};
    if (fstat(fd.get(), &after) || ::lstat(path.c_str(), &named) ||
        !same_stat(before, after) || !same_stat(after, named)) return std::nullopt;
    return text;
}

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t end = text.find('\n', pos);
        if (end == std::string::npos) return {};
        out.push_back(text.substr(pos, end - pos));
        pos = end + 1;
    }
    return out;
}

void update(ntr::Sha256& hash, std::string_view bytes) {
    hash.update(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
}

// Length framing makes distinct paths/values unambiguous.
void frame(ntr::Sha256& hash, std::string_view tag, std::string_view value) {
    update(hash, std::to_string(tag.size()));
    update(hash, ":");
    update(hash, tag);
    update(hash, std::to_string(value.size()));
    update(hash, ":");
    update(hash, value);
}

std::vector<fs::path> files_in(const fs::path& folder) {
    if (!fs::is_directory(fs::symlink_status(folder)))
        throw std::runtime_error("not a real kit directory: " + folder.string());
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        const auto status = entry.symlink_status();
        if (fs::is_directory(status)) continue;
        if (!fs::is_regular_file(status))
            throw std::runtime_error("not a regular kit file: " + entry.path().string());
        files.push_back(entry.path().lexically_relative(folder));
    }
    // Same component ordering as Python pathlib.Path used by phone.py.
    std::sort(files.begin(), files.end());
    return files;
}

FileDigest required(const fs::path& path) {
    auto digest = digest_file(path);
    if (!digest) throw std::runtime_error("cannot verify " + path.string());
    return *digest;
}

void hash_input(ntr::Sha256& hash, const fs::path& pack, const fs::path& name, bool optional = false) {
    const auto status = fs::symlink_status(pack / name);
    if (optional && status.type() == fs::file_type::not_found) {
        frame(hash, name.generic_string(), "absent");
        return;
    }
    const auto digest = required(pack / name);
    frame(hash, name.generic_string(), std::to_string(digest.bytes) + ":" + digest.sha256);
}

fs::path record_path(const fs::path& object) {
    fs::path path = object;
    path += ".cache";
    return path;
}

}  // namespace

std::optional<FileDigest> digest_file(const fs::path& path) {
    Fd fd(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    struct stat before{}, after{};
    if (fd.get() < 0 || fstat(fd.get(), &before) || !S_ISREG(before.st_mode) || before.st_size < 0)
        return std::nullopt;
    ntr::Sha256 sum;
    std::array<uint8_t, 64 << 10> block{};
    uint64_t total = 0;
    for (;;) {
        const ssize_t n = ::read(fd.get(), block.data(), block.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return std::nullopt;
        if (!n) break;
        sum.update(block.data(), size_t(n));
        total += uint64_t(n);
        if (total > uint64_t(before.st_size)) return std::nullopt;
    }
    struct stat named{};
    if (fstat(fd.get(), &after) || ::lstat(path.c_str(), &named) || !same_stat(before, after) ||
        !same_stat(after, named) || total != uint64_t(before.st_size))
        return std::nullopt;
    return FileDigest{total, sum.hex()};
}

std::string check_pack(const fs::path& pack) {
    const auto declared = read_small(pack / "pack-id", 64);
    if (!declared || !is_hex(*declared, 64)) throw std::runtime_error("invalid kit pack-id");
    ntr::Sha256 hash;
    for (const auto& name : files_in(pack)) {
        if (name == "pack-id") continue;
        const auto digest = required(pack / name);
        update(hash, name.generic_string() + " " + digest.sha256 + "\n");
    }
    const std::string actual = hash.hex();
    if (actual != *declared || read_small(pack / "pack-id", 64) != declared)
        throw std::runtime_error("kit pack-id does not match its files");
    return actual;
}

std::string code_id(const fs::path& pack, const std::string& compiler,
                    const std::string& cartridge_sha256, const std::string& module,
                    const std::string& game_code) {
    if (!is_hex(compiler, 64) || !is_hex(cartridge_sha256, 64) ||
        module.empty() || module.size() > 64 || !std::all_of(module.begin(), module.end(), [](unsigned char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '-' || c == '_';
        })) throw std::runtime_error("invalid preparation identity");
    ntr::Sha256 hash;
    frame(hash, "schema", "ntr-code-cache-1");
    frame(hash, "compiler", compiler);
    frame(hash, "cartridge", cartridge_sha256);
    frame(hash, "module", module);
    frame(hash, "game-code", game_code);
    for (const char* name : {"dumps.tsv", "manifest.tsv", "dsprot.tsv", "compile.txt"})
        hash_input(hash, pack, name);
    hash_input(hash, pack, "code_variants.tsv", true);
    for (const auto& file : files_in(pack / "include"))
        hash_input(hash, pack, fs::path("include") / file);
    const auto descriptor = read_small(pack / ("module-" + module + ".json"), 1 << 20);
    ntr::Json abi;
    std::string error;
    if (!descriptor || !ntr::json_parse(*descriptor, abi, error) || !abi.is_object())
        throw std::runtime_error("invalid kit module descriptor");
    // Engine version, title, icons and library paths are link/package
    // metadata. ABI and the actual game identity affect compiled code.
    for (const char* field : {"format_version", "abi_version", "abi", "game_id", "game_code", "module_id", "host_only"})
        frame(hash, field, ntr::json_write_compact(abi.get(field)));
    return hash.hex();
}

std::string object_id(const fs::path& pack, const std::string& compiler) {
    if (compiler.empty()) throw std::runtime_error("invalid compiler identity");
    ntr::Sha256 hash;
    frame(hash, "schema", "ntr-object-cache-2");
    frame(hash, "compiler", compiler);
    hash_input(hash, pack, "compile.txt");
    for (const auto& file : files_in(pack / "include"))
        hash_input(hash, pack, fs::path("include") / file);
    return hash.hex();
}

std::string link_id(const std::string& pack_id, const std::string& code) {
    ntr::Sha256 hash;
    frame(hash, "schema", "ntr-link-cache-1");
    frame(hash, "pack", pack_id);
    frame(hash, "code", code);
    return hash.hex();
}

std::string Stamp::text() const {
    return "NTR-CACHE-2\n" + code + "\n" + pack + "\n" + compiler + "\n" + cart_sha1 + "\n" +
           cart_sha256 + "\n" + pak_sha256 + "\n" + link + "\n" +
           (library_sha256.empty() ? "-" : library_sha256) + "\n";
}

std::optional<Stamp> Stamp::read(const fs::path& path) {
    const auto text = read_small(path);
    if (!text) return std::nullopt;
    const auto parts = lines(*text);
    if (parts.size() != 9 || parts[0] != "NTR-CACHE-2" || !is_hex(parts[1], 64) ||
        !is_hex(parts[2], 64) || !is_hex(parts[3], 64) || !is_hex(parts[4], 40) ||
        !is_hex(parts[5], 64) || !is_hex(parts[6], 64) || !is_hex(parts[7], 64) ||
        parts[7] != link_id(parts[2], parts[1]) || (parts[8] != "-" && !is_hex(parts[8], 64))) return std::nullopt;
    return Stamp{parts[1], parts[2], parts[3], parts[4], parts[5], parts[6], parts[7],
                 parts[8] == "-" ? std::string() : parts[8]};
}

bool Stamp::same_code(const Stamp& other) const {
    return code == other.code && compiler == other.compiler && cart_sha1 == other.cart_sha1 &&
           cart_sha256 == other.cart_sha256;
}

bool Stamp::same_link(const Stamp& other) const {
    return same_code(other) && pack == other.pack && link == other.link;
}

bool object_valid(const fs::path& object, const std::string& id, const FileDigest& source) {
    const auto text = read_small(record_path(object));
    if (!text) return false;
    const auto parts = lines(*text);
    if (parts.size() != 5 || parts[0] != "NTR-OBJECT-1" || parts[1] != id ||
        parts[2] != source.sha256 || !is_hex(parts[4], 64)) return false;
    uint64_t bytes = 0;
    const auto size = std::from_chars(parts[3].data(), parts[3].data() + parts[3].size(), bytes);
    if (size.ec != std::errc{} || size.ptr != parts[3].data() + parts[3].size() || bytes == 0) return false;
    const auto actual = digest_file(object);
    return actual && actual->bytes == bytes && actual->sha256 == parts[4];
}

void record_object(const fs::path& object, const std::string& id, const FileDigest& source) {
    const auto actual = required(object);
    if (!actual.bytes) throw std::runtime_error("empty compiled object: " + object.string());
    write_atomic(record_path(object), "NTR-OBJECT-1\n" + id + "\n" + source.sha256 + "\n" +
                 std::to_string(actual.bytes) + "\n" + actual.sha256 + "\n");
}

void write_atomic(const fs::path& path, const std::string& text) {
    fs::path part = path;
    part += ".part";
    // A previous interrupted write may have left this generated metadata.
    // Never open a symlink, never replace unrelated directories.
    std::error_code ignored;
    fs::remove(part, ignored);
    Fd fd(::open(part.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (fd.get() < 0) throw std::runtime_error("cannot write " + part.string());
    size_t at = 0;
    while (at < text.size()) {
        const ssize_t n = ::write(fd.get(), text.data() + at, text.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw std::runtime_error("cannot write " + part.string());
        at += size_t(n);
    }
    if (fsync(fd.get()) || ::rename(part.c_str(), path.c_str()))
        throw std::runtime_error("cannot commit " + path.string());
    Fd parent(::open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (parent.get() < 0 || fsync(parent.get()))
        throw std::runtime_error("cannot sync " + path.parent_path().string());
}

}  // namespace phone::cache
