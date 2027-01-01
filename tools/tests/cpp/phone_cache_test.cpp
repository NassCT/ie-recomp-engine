// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "prepare_cache.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include <ntr/common.h>

namespace fs = std::filesystem;
namespace cache = phone::cache;

#define CHECK(x) do { if (!(x)) { std::cerr << "CHECK failed: " #x << " at " << __LINE__ << '\n'; std::abort(); } } while (0)

static void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(text.data(), text.size());
    CHECK(bool(out));
}

static std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {(std::istreambuf_iterator<char>(in)), {}};
}

static std::string seal(const fs::path& pack) {
    std::vector<fs::path> paths;
    for (const auto& entry : fs::recursive_directory_iterator(pack))
        if (entry.is_regular_file() && entry.path() != pack / "pack-id")
            paths.push_back(entry.path());
    std::sort(paths.begin(), paths.end());
    ntr::Sha256 sum;
    for (const auto& path : paths) {
        const auto actual = cache::digest_file(path);
        CHECK(actual);
        const std::string line = path.lexically_relative(pack).generic_string() + " " +
                                 actual->sha256 + "\n";
        sum.update(reinterpret_cast<const uint8_t*>(line.data()), line.size());
    }
    const auto value = sum.hex();
    write(pack / "pack-id", value);
    return value;
}

static bool rejects(const fs::path& pack) {
    try { (void)cache::check_pack(pack); return false; }
    catch (const std::runtime_error&) { return true; }
}

int main(int argc, char** argv) {
    CHECK(argc >= 2);
    // Optionally check the actual game-free pack built by phone.py without
    // using or reading any cartridge.
    if (argc == 3) {
        std::cout << cache::check_pack(argv[2]) << '\n';
        return 0;
    }
    const fs::path root = argv[1], pack = root / "pack";
    write(pack / "dumps.tsv", std::string(40, '1') + "\tYEEF\tgame\n");
    write(pack / "manifest.tsv", "manifest");
    write(pack / "dsprot.tsv", "protection");
    write(pack / "compile.txt", "-O1\n--target=aarch64-linux-android24\n-I{pack}/include\n");
    write(pack / "include/ntr/guest_c.h", "header");
    write(pack / "include/a-b", "a-b");
    write(pack / "include/a/x", "a/x");
    write(pack / "runtime.o", "runtime-a");
    write(pack / "link.txt", "link-a");
    write(pack / "module-game.json", R"({"format_version":1,"abi_version":1,"abi":"arm64-v8a","game_id":"game","game_code":"YEEF","module_id":"game","host_only":true,"engine_version":"0.1.0","title":"Game"})");
    const std::string compiler(64, 'a'), cartridge(64, 'b');
    auto identity = [&](const std::string& cc = std::string(64, 'a'),
                        const std::string& rom = std::string(64, 'b')) {
        return cache::code_id(pack, cc, rom, "game", "YEEF");
    };
    const auto original_pack = seal(pack);
    CHECK(cache::check_pack(pack) == original_pack);
    const auto original_code = identity(), original_link = cache::link_id(original_pack, original_code);

    write(pack / "runtime.o", "runtime-b");
    write(pack / "link.txt", "link-b");
    const auto changed_pack = seal(pack);
    CHECK(changed_pack != original_pack && cache::check_pack(pack) == changed_pack);
    CHECK(identity() == original_code);
    CHECK(cache::link_id(changed_pack, identity()) != original_link);
    write(pack / "module-game.json", R"({"format_version":1,"abi_version":1,"abi":"arm64-v8a","game_id":"game","game_code":"YEEF","module_id":"game","host_only":true,"engine_version":"0.2.0","title":"Updated title"})");
    CHECK(identity() == original_code);  // not ABI/codegen inputs
    write(pack / "module-game.json", R"({"format_version":1,"abi_version":2,"abi":"arm64-v8a","game_id":"game","game_code":"YEEF","module_id":"game","host_only":true})");
    CHECK(identity() != original_code);
    write(pack / "module-game.json", R"({"format_version":1,"abi_version":1,"abi":"arm64-v8a","game_id":"game","game_code":"YEEF","module_id":"game","host_only":true})");
    CHECK(identity() == original_code);
    write(pack / "include/ntr/guest_c.h", "changed");
    CHECK(identity() != original_code);
    write(pack / "include/ntr/guest_c.h", "header");
    CHECK(identity() == original_code);
    write(pack / "compile.txt", "-O2\n--target=aarch64-linux-android24\n-I{pack}/include\n");
    CHECK(identity() != original_code);
    write(pack / "compile.txt", "-O1\n--target=aarch64-linux-android24\n-I{pack}/include\n");
    CHECK(identity() == original_code);
    write(pack / "code_variants.tsv", "");
    CHECK(identity() != original_code);
    fs::remove(pack / "code_variants.tsv");
    CHECK(identity() == original_code);
    CHECK(identity(std::string(64, 'c'), cartridge) != original_code);
    CHECK(identity(compiler, std::string(64, 'c')) != original_code);

    // An object depends on the compiler, its options and the headers; not on who wrote the C.
    const auto made = [&](const std::string& cc = "cc 1") { return cache::object_id(pack, cc); };
    const auto original_object = made();
    CHECK(made("cc 2") != original_object);
    for (const char* name : {"manifest.tsv", "dumps.tsv", "runtime.o", "link.txt"}) {
        const std::string before = read(pack / name);
        write(pack / name, "another");
        CHECK(made() == original_object);
        write(pack / name, before);
    }
    for (const char* name : {"compile.txt", "include/ntr/guest_c.h"}) {
        const std::string before = read(pack / name);
        write(pack / name, before + " ");
        CHECK(made() != original_object);
        write(pack / name, before);
    }
    write(pack / "include/new.h", "");
    CHECK(made() != original_object);
    fs::remove(pack / "include/new.h");
    CHECK(made() == original_object);

    const auto final_pack = seal(pack);
    CHECK(cache::check_pack(pack) == final_pack);
    write(pack / "runtime.o", "tampered");
    CHECK(rejects(pack));
    write(pack / "runtime.o", "runtime-b");
    CHECK(cache::check_pack(pack) == final_pack);
    write(root / "outside", "keep");
    fs::create_symlink(root / "outside", pack / "foreign");
    CHECK(rejects(pack));
    fs::remove(pack / "foreign");

    const fs::path source = root / "work/gen/unit.c", object = root / "work/obj/unit.o";
    write(source, "void unit(void) {}");
    write(object, "synthetic object A");
    const auto source_digest = cache::digest_file(source);
    CHECK(source_digest && !cache::object_valid(object, original_code, *source_digest));
    cache::record_object(object, original_code, *source_digest);
    CHECK(cache::object_valid(object, original_code, *source_digest));
    write(object, "synthetic object B");  // same length, different bytes
    CHECK(!cache::object_valid(object, original_code, *source_digest));
    write(object, "synthetic object A");
    CHECK(cache::object_valid(object, original_code, *source_digest));
    CHECK(!cache::object_valid(object, identity(compiler, std::string(64, 'c')), *source_digest));
    write(source, "void unit(int a) {}");
    CHECK(!cache::object_valid(object, original_code, *cache::digest_file(source)));
    write(source, "void unit(void) {}");
    const fs::path record = object.string() + ".cache";
    const auto original_record = read(record);
    write(record, "NTR-OBJECT-1\ntorn");
    write(record.string() + ".part", original_record);
    CHECK(!cache::object_valid(object, original_code, *source_digest));
    cache::record_object(object, original_code, *source_digest);
    CHECK(cache::object_valid(object, original_code, *source_digest));

    fs::remove(object);
    fs::create_symlink(root / "outside", object);
    CHECK(!cache::object_valid(object, original_code, *source_digest));
    CHECK(read(root / "outside") == "keep");
    fs::remove(object);
    write(object, "synthetic object A");
    fs::remove(record);
    fs::create_symlink(root / "outside", record);
    CHECK(!cache::object_valid(object, original_code, *source_digest));
    cache::record_object(object, original_code, *source_digest);
    CHECK(cache::object_valid(object, original_code, *source_digest));
    CHECK(read(root / "outside") == "keep");

    cache::Stamp stamp{original_code, original_pack, compiler, std::string(40, '1'), cartridge,
                       std::string(64, 'd'), original_link, {}};
    const fs::path stamp_path = root / "work/stamp";
    cache::write_atomic(stamp_path, stamp.text());
    const auto saved = cache::Stamp::read(stamp_path);
    CHECK(saved && saved->same_code(stamp) && saved->same_link(stamp));
    stamp.pack = changed_pack;
    stamp.link = cache::link_id(stamp.pack, stamp.code);
    CHECK(saved->same_code(stamp) && !saved->same_link(stamp));
    stamp.code = identity(compiler, std::string(64, 'c'));
    CHECK(!saved->same_code(stamp));
    write(stamp_path, "old-era stamp\n");
    CHECK(!cache::Stamp::read(stamp_path));
    write(stamp_path.string() + ".part", saved->text());
    CHECK(!cache::Stamp::read(stamp_path));
    cache::write_atomic(stamp_path, saved->text());
    CHECK(cache::Stamp::read(stamp_path));
    std::cout << "phone preparation cache identity, immutable inputs, integrity, atomic records OK\n";
}
