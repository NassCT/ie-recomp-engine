// See prepare.h. The pack (tools/phone.py pack) says everything about the game:
//   dumps.tsv            SHA-1 <tab> game code <tab> module id, one line per known cartridge
//   module-<id>.json     the module's description, but for two SHA-256
//   compile.txt link.txt the arguments, one per line; {pack} {objects} {out} are replaced
//   manifest.tsv dsprot.tsv code_variants.tsv   the translator's lists
//   achievements/        copied as they are
//   pack-id              changes when anything above does
#include "prepare.h"
#include "prepare_cache.h"
#include "compile_measurement.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <condition_variable>
#include <cstring>
#include <cstdio>
#include <iterator>
#include <limits>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <dlfcn.h>
#include <unistd.h>

#include <ntr/common.h>
#include <ntr/json.h>

#include "cartridge.h"
#include "pak.h"
#include "program.h"

namespace fs = std::filesystem;

namespace {

// Beside the data package: the translated C, the objects, the library twice while it is linked.
constexpr uint64_t kWorkRoom = 260ull << 20;

struct Stopped {};
struct Unknown {};
struct LinkFailure : std::runtime_error { using std::runtime_error::runtime_error; };
struct NoRoom {
    uint64_t missing;
};

std::string read_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    if (!in.is_open() || in.bad()) throw std::runtime_error("cannot read " + path.string());
    return text;
}

void replace_all(std::string& text, const std::string& what, const std::string& by) {
    for (size_t at = 0; (at = text.find(what, at)) != std::string::npos; at += by.size()) text.replace(at, what.size(), by);
}

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

std::string sha256_of(const fs::path& path) {
    xlat::RomFile file(path);
    ntr::Sha256 sum;
    std::vector<uint8_t> block(1 << 20);
    for (uint64_t at = 0; at < file.size(); at += block.size()) {
        const size_t n = size_t(std::min<uint64_t>(block.size(), file.size() - at));
        file.read(at, block.data(), n);
        sum.update(block.data(), n);
    }
    return sum.hex();
}

struct Dump {
    std::string sha1, code, id;
};

class Preparation {
public:
    explicit Preparation(const IePrepare& what, IeCompileProgress measured)
        : what_(what), measured_(measured), pack_(what.pack), work_(what.work),
          rom_(what.cartridge ? std::make_unique<xlat::RomFile>(fs::path(what.cartridge))
                              : std::make_unique<xlat::RomFile>(what.cartridge_fd)) {}

    void run() {
        tell(IE_STEP_READ, 0);
        pack_id_ = phone::cache::check_pack(pack_);
        compiler_id_ = sha256_of(own_file());
        const std::string cc = ie_cc_id();
        object_id_ = phone::cache::object_id(pack_, cc.empty() ? compiler_id_ : cc);
        load_dumps();
        fs::create_directories(work_);
        if (!fs::is_directory(fs::symlink_status(work_))) throw std::runtime_error("invalid preparation directory");
        if (read()) {
            if (what_.progress) what_.progress(what_.user, IE_STEP_FINISH, 1000);
            return;
        }
        translate();
        const bool reused = compile();
        try {
            link();
        } catch (const LinkFailure&) {
            // A linker problem may be an incompatible cached object even
            // when its bytes are intact. Once only, rebuild all generated
            // objects; the installed game is never touched by this work.
            if (!reused) throw;
            fs::remove_all(objects());
            compile(/*retry in the linking step=*/true);
            link(/*progress starts after retry=*/800);
        }
        finish();
    }

private:
    void tell(int step, uint64_t done, uint64_t all = 1000) {
        if (what_.progress && what_.progress(what_.user, step, all ? int(static_cast<unsigned __int128>(done) * 1000 / all) : 1000)) throw Stopped{};
    }

    void tell_compile(const phone::CompileMeasurement& m, bool retry) {
        // Old C callers retain their monotone legacy LINK estimate during
        // the one fallback retry. A measured caller gets the actual phase.
        const uint64_t done = m.source_bytes_total ? m.source_bytes_done : m.completed;
        const uint64_t total = m.source_bytes_total ? m.source_bytes_total : m.total;
        if (retry && !measured_) tell(IE_STEP_LINK, total ? uint64_t(static_cast<unsigned __int128>(done) * 800 / total) : 0);
        else tell(IE_STEP_COMPILE, done, total);
        if (measured_ && measured_(what_.user, retry ? 2 : 1, m.completed, m.total, m.reused,
                                   m.source_bytes_done, m.source_bytes_total)) throw Stopped{};
    }

    void load_dumps() {
        for (const std::string& line : lines_of(read_text(pack_ / "dumps.tsv"))) {
            std::istringstream f(line);
            Dump d;
            if (!(f >> d.sha1 >> d.code >> d.id) || d.sha1.size() != 40 ||
                !std::all_of(d.sha1.begin(), d.sha1.end(), [](char c) {
                    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                }) || d.code.size() != 4 || d.id.empty() || d.id.size() > 64 ||
                !std::all_of(d.id.begin(), d.id.end(), [](char c) {
                    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                           (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
                })) throw std::runtime_error("bad line in dumps.tsv: " + line);
            dumps_.push_back(d);
        }
        // Another game's cartridge is refused at once, not after reading it whole.
        uint8_t code[4];
        if (rom_->size() < 0x200) throw Unknown{};
        rom_->read(0x0C, code, sizeof code);
        const std::string mine(code, code + 4);
        if (std::none_of(dumps_.begin(), dumps_.end(), [&](const Dump& d) { return d.code == mine; })) throw Unknown{};
    }

    // Read the whole cartridge every time: it could be another file than
    // before interruption. The stable code identity includes a SHA-256 of
    // every byte, in addition to the known cartridge's original SHA-1.
    bool read() {
        const fs::path pak = work_ / "game.pak", stamp = work_ / "stamp";
        for (const char* name : {"game.pak.part", "library.so", "library.so.part", "module.part", "stamp.part"})
            fs::remove_all(work_ / name);
        const auto before = phone::cache::Stamp::read(stamp);
        const bool have_pak = fs::is_regular_file(fs::symlink_status(pak));
        const bool maybe_ready = std::any_of(dumps_.begin(), dumps_.end(), [&](const Dump& d) {
            return fs::is_directory(fs::symlink_status(work_ / ("module-" + d.id)));
        });
        // Do not overwrite another interrupted cartridge while checking an
        // unknown file. A newly made PAK is not published as a module.
        const bool write_now = !have_pak && !maybe_ready;
        const auto count = [&](uint64_t at) {
            tell(IE_STEP_READ, rom_->size() ? at * (write_now ? 1000 : 800) / rom_->size() : 0);
            return true;
        };
        if (!maybe_ready) need_room((have_pak ? 0 : rom_->size()) + kWorkRoom - std::min(kWorkRoom, used()));
        std::string cart_sha256;
        const std::string sha1 = phone::read_cartridge(*rom_, write_now ? pak : fs::path(), count, &cart_sha256);
        const auto found = std::find_if(dumps_.begin(), dumps_.end(), [&](const Dump& d) { return d.sha1 == sha1; });
        if (found == dumps_.end()) {
            if (write_now) fs::remove(pak);
            throw Unknown{};
        }
        dump_ = *found;
        stamp_.code = phone::cache::code_id(pack_, compiler_id_, cart_sha256, dump_.id, dump_.code);
        stamp_.pack = pack_id_;
        stamp_.compiler = compiler_id_;
        stamp_.cart_sha1 = sha1;
        stamp_.cart_sha256 = cart_sha256;
        stamp_.link = phone::cache::link_id(pack_id_, stamp_.code);
        if (is_ready(dump_)) {
            tell(IE_STEP_READ, 1000);
            return true;
        }

        // Now that the edition is known: the objects of the others leave no more room for this one.
        need_room(kWorkRoom - std::min(kWorkRoom, used()));

        // Any code/ABI/cart/compiler change starts its own preparation. The
        // objects stay whatever changed: each one says what it was made from.
        const bool same_code = before && before->same_code(stamp_);
        bool keep_pak = write_now;
        if (!write_now && before && before->compiler == compiler_id_ &&
            before->cart_sha1 == sha1 && before->cart_sha256 == cart_sha256 && have_pak) {
            const auto actual = phone::cache::digest_file(pak);
            keep_pak = actual && actual->sha256 == before->pak_sha256 && phone::sha1_of_pak(pak) == sha1;
        }
        if (!same_code) clear(keep_pak);
        if (!keep_pak) {
            fs::remove(pak);
            need_room(rom_->size() + kWorkRoom - std::min(kWorkRoom, used()));
            std::string again_sha256;
            const auto again = phone::read_cartridge(*rom_, pak, [&](uint64_t at) {
                tell(IE_STEP_READ, 800 + (rom_->size() ? at * 200 / rom_->size() : 0));
                return true;
            }, &again_sha256);
            if (again != sha1 || again_sha256 != cart_sha256) throw Unknown{};
        }
        const auto actual = phone::cache::digest_file(pak);
        if (!actual || phone::sha1_of_pak(pak) != sha1) throw std::runtime_error("invalid cartridge package");
        stamp_.pak_sha256 = actual->sha256;
        phone::cache::write_atomic(stamp, stamp_.text());
        tell(IE_STEP_READ, 1000);
        return false;
    }

    // Only the app's own, complete ready module may be returned without
    // relinking. Keep the separately installed module and its data alone.
    static bool safe_relative(const std::string& path) {
        const fs::path rel(path);
        if (path.empty() || rel.is_absolute() || path.find('\\') != std::string::npos) return false;
        return std::all_of(rel.begin(), rel.end(), [](const fs::path& part) {
            return part != "." && part != ".." && !part.empty();
        });
    }

    static fs::path ready_file(const fs::path& dir, const std::string& path) {
        if (!safe_relative(path)) return {};
        const fs::path rel(path);
        fs::path full = dir;
        for (auto part = rel.begin(); part != rel.end(); ++part) {
            full /= *part;
            const bool last = std::next(part) == rel.end();
            const auto status = fs::symlink_status(full);
            if (last ? !fs::is_regular_file(status) : !fs::is_directory(status)) return {};
        }
        return full;
    }

    bool is_ready(const Dump& d) const {
        try {
            const fs::path ready = work_ / ("module-" + d.id);
            if (!fs::is_directory(fs::symlink_status(ready))) return false;
            const auto saved = phone::cache::Stamp::read(work_ / ("stamp-" + d.id));
            if (!saved || !saved->same_link(stamp_) || saved->library_sha256.empty()) return false;
            const auto manifest = ready_file(ready, "module.json");
            if (manifest.empty()) return false;
            ntr::Json about;
            std::string error;
            if (!ntr::json_parse(read_text(manifest), about, error) || !about.is_object()) return false;
            const auto library = ready_file(ready, about.get("library").as_string());
            const auto pak = ready_file(ready, about.get("pak").as_string());
            if (library.empty() || pak.empty()) return false;
            const auto lib_sum = phone::cache::digest_file(library), pak_sum = phone::cache::digest_file(pak);
            return lib_sum && pak_sum && lib_sum->sha256 == saved->library_sha256 &&
                   pak_sum->sha256 == saved->pak_sha256 && phone::sha1_of_pak(pak) == saved->cart_sha1 &&
                   about.get("library_sha256").as_string() == saved->library_sha256 &&
                   about.get("pak_sha256").as_string() == saved->pak_sha256;
        } catch (const std::exception&) {
            return false;  // never use an unreadable or damaged ready module
        }
    }

    // The file this code was loaded from.
    static fs::path own_file() {
        Dl_info info{};
        if (dladdr(reinterpret_cast<const void*>(&ie_prepare), &info) && info.dli_fname && info.dli_fname[0] == '/')
            return info.dli_fname;
        return "/proc/self/exe";
    }

    void translate() {
        tell(IE_STEP_TRANSLATE, 0);
        const fs::path modules = work_ / "modules", variants = pack_ / "code_variants.tsv",
                       gen = work_ / "gen", part = work_ / "gen.part";
        // Start translation from its real inputs each time, never from a
        // partially written directory (compiled objects remain separate).
        fs::remove_all(modules);
        fs::remove_all(gen);  // the old C is not needed to validate kept objects
        fs::remove_all(part);
        xlat::extract_cartridge(*rom_, modules, pack_ / "dsprot.tsv", fs::exists(variants) ? variants : fs::path());
        tell(IE_STEP_TRANSLATE, 200);
        std::string manifest = read_text(pack_ / "manifest.tsv");
        replace_all(manifest, "{modules}", modules.string());
        phone::cache::write_atomic(work_ / "manifest.tsv", manifest);
        xlat::write_program((work_ / "manifest.tsv").string(), part, /*emit_c=*/true, 0, /*quiet=*/true);
        // A document provider can change a file between reading and
        // translation. Reject a changed cartridge before using any object.
        tell(IE_STEP_TRANSLATE, 850);
        std::string again_sha256;
        const auto again = phone::read_cartridge(*rom_, fs::path(), [&](uint64_t at) {
            tell(IE_STEP_TRANSLATE, 850 + (rom_->size() ? at * 150 / rom_->size() : 0));
            return true;
        }, &again_sha256);
        if (again != stamp_.cart_sha1 || again_sha256 != stamp_.cart_sha256) throw Unknown{};
        fs::rename(part, gen);
        tell(IE_STEP_TRANSLATE, 1000);
    }

    std::vector<std::string> arguments(const char* file) const {
        std::vector<std::string> out = lines_of(read_text(pack_ / file));
        for (std::string& a : out) {
            replace_all(a, "{pack}", pack_.string());
            replace_all(a, "{objects}", (work_ / "objects.txt").string());
            replace_all(a, "{out}", (work_ / "library.so").string());
        }
        return out;
    }

    bool compile(bool retry = false) {
        const fs::path gen = work_ / "gen", obj = objects();
        fs::create_directories(obj);
        if (!fs::is_directory(fs::symlink_status(obj.parent_path())) || !fs::is_directory(fs::symlink_status(obj))) throw std::runtime_error("invalid object cache directory");
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(gen))
            if (e.path().extension() == ".c") {
                if (!fs::is_regular_file(e.symlink_status())) throw std::runtime_error("invalid generated C");
                files.push_back(e.path());
            }
        if (files.empty()) throw std::runtime_error("no generated C to compile");
        // The largest first: no long file left alone at the end.
        std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
            const auto x = fs::file_size(a), y = fs::file_size(b);
            return x != y ? x > y : a < b;
        });
        const std::vector<std::string> flags = arguments("compile.txt");
        phone::CompileMeasurement measurement;
        measurement.total = files.size();
        std::vector<uint64_t> sizes;
        sizes.reserve(files.size());
        for (const fs::path& f : files) {
            const uint64_t bytes = fs::file_size(f);
            if (bytes > std::numeric_limits<uint64_t>::max() - measurement.source_bytes_total)
                throw std::runtime_error("generated source inventory too large");
            measurement.source_bytes_total += bytes;
            sizes.push_back(bytes);
        }
        // The denominator is available before the first worker starts.
        tell_compile(measurement, retry);

        std::mutex lock;
        std::condition_variable ended;
        std::atomic<size_t> next{0};
        std::atomic<bool> stop{false};
        int running = 0;
        std::string wrong;
        auto worker = [&] {
            for (size_t k; !stop && (k = next++) < files.size();) {
                const std::string in = files[k].string(), out = (obj / files[k].stem()).string() + ".o";
                char said[4096] = "";
                bool good = true, cached = false;
                try {
                    const auto source = phone::cache::digest_file(files[k]);
                    if (!source) throw std::runtime_error("cannot verify generated C");
                    if (source->bytes != sizes[k]) throw std::runtime_error("generated source inventory changed");
                    if (phone::cache::object_valid(out, object_id_, *source)) {
                        cached = true;
                    } else {
                        // Only these generated filenames; never follow
                        // a leftover symlink or an uncommitted .part.
                        fs::path incomplete = out, record = out;
                        incomplete += ".part";
                        record += ".cache";
                        fs::remove(incomplete);
                        fs::remove(out);
                        fs::remove(record);
                        std::vector<const char*> args;
                        for (const std::string& f : flags) args.push_back(f.c_str());
                        for (const char* more : {"-c", in.c_str(), "-o", out.c_str()}) args.push_back(more);
                        good = ie_cc_compile(args.data(), int(args.size()), said, sizeof said) == 0;
                        if (good) {
                            const auto again = phone::cache::digest_file(files[k]);
                            if (!again || again->sha256 != source->sha256 || again->bytes != source->bytes)
                                throw std::runtime_error("generated C changed during compilation");
                            phone::cache::record_object(out, object_id_, *source);
                        }
                    }
                } catch (const std::exception& e) {
                    std::snprintf(said, sizeof said, "%s", e.what());
                    good = false;
                }
                std::lock_guard<std::mutex> hold(lock);
                if (good && !measurement.complete(sizes[k], cached)) {
                    std::snprintf(said, sizeof said, "%s", "generated source inventory mismatch");
                    good = false;
                }
                if (!good) {
                    if (wrong.empty()) wrong = files[k].filename().string() + ": " + said;
                    stop = true;
                }
            }
            std::lock_guard<std::mutex> hold(lock);
            running--;
            ended.notify_one();
        };
        std::vector<std::thread> workers;
        struct Join {  // also when this thread leaves by an exception
            std::vector<std::thread>& all;
            std::atomic<bool>& stop;
            ~Join() {
                stop = true;
                for (auto& t : all) t.join();
            }
        } join{workers, stop};
        const int jobs = std::max(1, std::min(what_.jobs, 8));
        running = jobs;
        for (int i = 0; i < jobs; i++) {
            try {
                workers.emplace_back(worker);
            } catch (const std::system_error&) {  // no thread left: fewer will do
                std::lock_guard<std::mutex> hold(lock);
                running -= jobs - i;
                if (i == 0) throw;
                break;
            }
        }
        std::unique_lock<std::mutex> hold(lock);
        while (running > 0) {
            ended.wait_for(hold, std::chrono::milliseconds(200), [&] { return running == 0; });
            const auto now = measurement;
            const bool failed = !wrong.empty();
            hold.unlock();
            if (!failed) tell_compile(now, retry);
            hold.lock();
        }
        if (!wrong.empty()) throw std::runtime_error(wrong);
        if (measurement.completed != measurement.total || measurement.source_bytes_done != measurement.source_bytes_total)
            throw std::runtime_error("incomplete compile inventory");
        return measurement.reused != 0;
    }

    void link(int first = 0) {
        tell(IE_STEP_LINK, first);
        if (phone::cache::check_pack(pack_) != pack_id_) throw std::runtime_error("kit changed during preparation");
        std::vector<std::string> made;
        for (const auto& e : fs::directory_iterator(work_ / "gen"))
            if (e.path().extension() == ".c") {
                const auto source = phone::cache::digest_file(e.path());
                const std::string object = (objects() / e.path().stem()).string() + ".o";
                if (!source || !phone::cache::object_valid(object, object_id_, *source))
                    throw LinkFailure("compiled object changed before link");
                made.push_back(object);
            }
        if (made.empty()) throw LinkFailure("no compiled C to link");
        std::sort(made.begin(), made.end());
        std::string list;
        uint64_t room = 0;
        for (const std::string& o : made) {
            list += "\"" + o + "\"\n";
            room += fs::file_size(o);
        }
        for (const auto& e : fs::directory_iterator(pack_)) if (e.path().extension() == ".o") room += e.file_size();
        need_room(room);  // the linker only says that writing failed
        phone::cache::write_atomic(work_ / "objects.txt", list);
        const std::vector<std::string> args = arguments("link.txt");
        std::vector<const char*> argv;
        for (const std::string& a : args) argv.push_back(a.c_str());
        char said[4096] = "";
        if (ie_cc_link(argv.data(), int(argv.size()), said, sizeof said) != 0) {
            // A damaged object would fail the same way for ever.
            fs::remove_all(objects());
            throw LinkFailure(std::string("link: ") + said);
        }
        tell(IE_STEP_LINK, 1000);
    }

    void finish() {
        tell(IE_STEP_FINISH, 0);
        const fs::path module = work_ / "module.part", ready = work_ / ("module-" + dump_.id);
        fs::remove_all(module);
        std::string about = read_text(pack_ / ("module-" + dump_.id + ".json"));
        const std::string library = field(about, "library"), pak = field(about, "pak");
        if (!safe_relative(library) || !safe_relative(pak) || library == pak ||
            library == "module.json" || pak == "module.json")
            throw std::runtime_error("unsafe kit module path");
        fs::create_directories((module / library).parent_path());
        fs::create_directories((module / pak).parent_path());
        const std::string pak_sum = sha256_of(work_ / "game.pak");
        if (pak_sum != stamp_.pak_sha256) throw std::runtime_error("cartridge package changed during preparation");
        tell(IE_STEP_FINISH, 700);
        const std::string lib_sum = sha256_of(work_ / "library.so");
        stamp_.library_sha256 = lib_sum;
        replace_all(about, "{pak_sha256}", pak_sum);
        replace_all(about, "{library_sha256}", lib_sum);
        phone::cache::write_atomic(module / "module.json", about);
        if (fs::exists(pack_ / "achievements"))
            fs::copy(pack_ / "achievements", module / "game" / "achievements", fs::copy_options::recursive);
        fs::rename(work_ / "library.so", module / library);
        fs::rename(work_ / "game.pak", module / pak);
        // All of it on the disk before the app can see it: it trusts what is there after a power cut.
        ::sync();
        // The replacement is complete on disk before retiring an older
        // *uninstalled* staging module. A missing/mismatched stamp after a
        // power cut is a cache miss; the separately installed game is never
        // part of this directory or touched here.
        fs::remove_all(ready);
        fs::rename(module, ready);
        phone::cache::write_atomic(work_ / ("stamp-" + dump_.id), stamp_.text());
        ::sync();
        // The app takes only the module; the rest is this side's. Its end does not depend on this.
        // The objects it is made of stay, for the next kit: most of them will do again.
        std::error_code gone;
        keep_only_used(gone);
        for (const char* name : kScratch) fs::remove_all(work_ / name, gone);
        if (what_.progress) what_.progress(what_.user, IE_STEP_FINISH, 1000);  // too late to stop
    }

    // The value of a plain "name": "value" line of the pack's own JSON.
    static std::string field(const std::string& json, const std::string& name) {
        const std::string key = "\"" + name + "\": \"";
        const size_t at = json.find(key);
        const size_t end = at == std::string::npos ? at : json.find('"', at + key.size());
        if (end == std::string::npos) throw std::runtime_error("no " + name + " in the module's description");
        return json.substr(at + key.size(), end - at - key.size());
    }

    // Each version of the game has its own (IE2 has two): preparing one leaves the other's.
    fs::path objects() const { return work_ / "obj" / dump_.id; }

    void keep_only_used(std::error_code& gone) const {
        std::vector<fs::path> old;
        // Older versions of the app put the objects one folder above.
        std::error_code unread;
        for (fs::directory_iterator it(work_ / "obj", unread), end; !unread && it != end; it.increment(unread))
            if (!it->is_directory(gone)) old.push_back(it->path());
        gone.clear();
        for (fs::directory_iterator it(objects(), gone), end; !gone && it != end; it.increment(gone)) {
            const fs::path name = it->path().filename();
            const fs::path object = name.extension() == ".cache" ? name.stem() : name;
            std::error_code none;
            if (object.extension() != ".o" || !fs::exists(work_ / "gen" / (object.stem().string() + ".c"), none)) old.push_back(it->path());
        }
        for (const fs::path& p : old) fs::remove_all(p, gone);
    }

    static constexpr const char* kScratch[] = {"stamp", "stamp.part", "manifest.tsv", "manifest.tsv.part",
                                               "objects.txt", "objects.txt.part", "modules", "gen", "gen.part"};

    // Work under way; never a finished module nor its objects.
    void clear(bool keep_pak = false) {
        for (const char* name : kScratch) fs::remove_all(work_ / name);
        if (!keep_pak) fs::remove(work_ / "game.pak");
    }

    // What is there already of the work's room. Before the cartridge is known, any edition's objects.
    uint64_t used() const {
        uint64_t sum = 0;
        for (const fs::path& made : {work_ / "modules", work_ / "gen", dump_.id.empty() ? work_ / "obj" : objects()}) {
            std::error_code none;
            for (fs::recursive_directory_iterator it(made, none), end; !none && it != end; it.increment(none))
                if (it->is_regular_file(none)) sum += it->file_size(none);
        }
        return sum;
    }

    void need_room(uint64_t bytes) const {
        std::error_code unknown;
        const uint64_t free = fs::space(work_, unknown).available;
        if (!unknown && free < bytes) throw NoRoom{bytes - free};
    }

    const IePrepare& what_;
    IeCompileProgress measured_;
    fs::path pack_, work_;
    std::unique_ptr<xlat::RomFile> rom_;
    std::vector<Dump> dumps_;
    Dump dump_;
    std::string pack_id_, compiler_id_, object_id_;
    phone::cache::Stamp stamp_;
};

void tell(const std::string& text, char* message, size_t size) {
    if (!message || !size) return;
    const size_t n = std::min(text.size(), size - 1);
    std::memcpy(message, text.data(), n);
    message[n] = 0;
}

}  // namespace

int ie_prepare(const IePrepare* what, char* message, size_t size) {
    return ie_prepare_measured(what, nullptr, message, size);
}

int ie_prepare_measured(const IePrepare* what, IeCompileProgress measured, char* message, size_t size) {
    tell("", message, size);
    // Some Android document providers hand out a pipe instead of a file. The
    // translator must seek to read a cartridge in pieces; do not copy it silently.
    if (!what->cartridge && ::lseek(what->cartridge_fd, 0, SEEK_CUR) == -1 && errno == ESPIPE) {
        return IE_LOCAL_FILE_REQUIRED;
    }
    try {
        Preparation(*what, measured).run();
        return IE_DONE;
    } catch (const Stopped&) {
        return IE_STOPPED;
    } catch (const Unknown&) {
        return IE_UNKNOWN_CARTRIDGE;
    } catch (const NoRoom& e) {
        tell(std::to_string((e.missing >> 20) + 1), message, size);
        return IE_NO_ROOM;
    } catch (const std::exception& e) {
        // Whatever failed, a full disk is what the player must hear about.
        std::error_code unknown;
        const uint64_t free = std::filesystem::space(what->work, unknown).available;
        if (!unknown && free < (16u << 20)) {
            tell(std::to_string((kWorkRoom - free) >> 20), message, size);
            return IE_NO_ROOM;
        }
        tell(e.what(), message, size);
        return IE_FAILED;
    }
}
