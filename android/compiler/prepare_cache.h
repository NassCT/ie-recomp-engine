// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
// Trusted, local preparation work: a full pack identifies the link, while
// only the compiler's own inputs identify reusable C objects.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace phone::cache {

struct FileDigest {
    uint64_t bytes = 0;
    std::string sha256;
};

// A regular file, without following a final symlink. A missing, torn or
// unreadable file is never reusable.
std::optional<FileDigest> digest_file(const std::filesystem::path& path);

// Recompute tools/phone.py's pack-id from every actual file. A missing or
// mismatched id, unexpected symlink or unreadable file is an invalid kit.
std::string check_pack(const std::filesystem::path& pack);

// Hash only code generation inputs, including the compiler/translator, ABI
// fields of the selected descriptor, source lists, flags, every include,
// and the entire verified cartridge. The runtime object and link metadata
// do not identify generated C.
std::string code_id(const std::filesystem::path& pack, const std::string& compiler,
                    const std::string& cartridge_sha256, const std::string& module,
                    const std::string& game_code);
std::string link_id(const std::string& pack_id, const std::string& code_id);

struct Stamp {
    std::string code, pack, compiler, cart_sha1, cart_sha256, pak_sha256, link, library_sha256;
    std::string text() const;
    static std::optional<Stamp> read(const std::filesystem::path& path);
    bool same_code(const Stamp& other) const;
    bool same_link(const Stamp& other) const;
};

// What an object is made from besides its own C: the compiler, its options and the headers. Neither
// the cartridge nor the translator: whatever wrote it, the same C gives the same object. So the
// objects of a game survive a new kit, where most of its C comes out the same.
std::string object_id(const std::filesystem::path& pack, const std::string& compiler);

// An object is trusted only if both its current bytes and its current
// generated C inputs match its atomically published record. Missing or
// corrupted records (including older preparations) require compilation.
bool object_valid(const std::filesystem::path& object, const std::string& object_id,
                  const FileDigest& source);
void record_object(const std::filesystem::path& object, const std::string& object_id,
                   const FileDigest& source);

// For generated metadata only, not for user content. A record is visible
// under its final name only after all bytes are synced.
void write_atomic(const std::filesystem::path& path, const std::string& text);

}  // namespace phone::cache
