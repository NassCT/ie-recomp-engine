// See prepare.h. The pack (tools/phone.py pack) says everything about the game:
//   dumps.tsv            SHA-1 <tab> game code <tab> module id, one line per known cartridge
//   module-<id>.json     the module's description, but for two SHA-256
//   compile.txt link.txt the arguments, one per line; {pack} {objects} {out} are replaced
//   manifest.tsv dsprot.tsv code_variants.tsv   the translator's lists
//   achievements/        copied as they are
//   pack-id              changes when anything above does
#include "prepare.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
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

#include "cartridge.h"
#include "pak.h"
#include "program.h"

namespace fs = std::filesystem;

namespace {

// Beside the data package: the translated C, the objects, the library twice while it is linked.
constexpr uint64_t kWorkRoom = 260ull << 20;

struct Stopped {};
struct Unknown {};
struct NoRoom {
    uint64_t missing;
};

std::string read_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    if (!in.is_open() || in.bad()) throw std::runtime_error("cannot read " + path.string());
    return text;
}

void write_text(const fs::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    if (!out) throw std::runtime_error("cannot write " + path.string());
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
    explicit Preparation(const IePrepare& what)
        : what_(what), pack_(what.pack), work_(what.work),
          rom_(what.cartridge ? std::make_unique<xlat::RomFile>(fs::path(what.cartridge))
                              : std::make_unique<xlat::RomFile>(what.cartridge_fd)) {}

    void run() {
        tell(IE_STEP_READ, 0);
        load_dumps();
        fs::create_directories(work_);
        if (read()) {
            if (what_.progress) what_.progress(what_.user, IE_STEP_FINISH, 1000);
            return;
        }
        translate();
        compile();
        link();
        finish();
    }

private:
    void tell(int step, uint64_t done, uint64_t all = 1000) {
        if (what_.progress && what_.progress(what_.user, step, all ? int(done * 1000 / all) : 1000)) throw Stopped{};
    }

    void load_dumps() {
        for (const std::string& line : lines_of(read_text(pack_ / "dumps.tsv"))) {
            std::istringstream f(line);
            Dump d;
            if (!(f >> d.sha1 >> d.code >> d.id)) throw std::runtime_error("bad line in dumps.tsv: " + line);
            dumps_.push_back(d);
        }
        // Another game's cartridge is refused at once, not after reading it whole.
        uint8_t code[4];
        if (rom_->size() < 0x200) throw Unknown{};
        rom_->read(0x0C, code, sizeof code);
        const std::string mine(code, code + 4);
        if (std::none_of(dumps_.begin(), dumps_.end(), [&](const Dump& d) { return d.code == mine; })) throw Unknown{};
    }

    // Read the whole cartridge every time: it could be another file than before the interruption.
    // True when its module is already there.
    bool read() {
        const fs::path pak = work_ / "game.pak", stamp = work_ / "stamp";
        std::error_code none;
        // What a run ended by force can leave, and nobody goes on with.
        for (const char* name : {"game.pak.part", "library.so", "library.so.part", "module.part"}) fs::remove_all(work_ / name);
        // The translator and the compiler are not in the pack: a new kit may bring only them.
        const std::string made_by = read_text(pack_ / "pack-id") + "\n" + sha256_of(own_file()) + "\n";
        const std::string before = fs::exists(stamp, none) ? read_text(stamp) : "";
        if (before.rfind(made_by, 0) != 0) clear();
        const auto count = [&](uint64_t at) {
            tell(IE_STEP_READ, at, rom_->size());
            return true;
        };
        const bool have_pak = fs::exists(pak, none);
        const bool maybe_ready = std::any_of(dumps_.begin(), dumps_.end(), [&](const Dump& d) { return is_ready(d, made_by); });
        const bool write_now = !have_pak && !maybe_ready;
        if (!maybe_ready) need_room((have_pak ? 0 : rom_->size()) + kWorkRoom - std::min(kWorkRoom, used()));
        const std::string sha1 = phone::read_cartridge(*rom_, write_now ? pak : fs::path(), count);
        const auto found = std::find_if(dumps_.begin(), dumps_.end(), [&](const Dump& d) { return d.sha1 == sha1; });
        if (found == dumps_.end()) {
            if (write_now) fs::remove(pak);  // the work already done, if any, is another file's
            throw Unknown{};
        }
        dump_ = *found;
        stamp_ = made_by + sha1 + "\n";
        if (is_ready(dump_, made_by)) return true;
        if (before != stamp_) {
            // Another version of the same game, or the first time.
            if (!write_now) clear();
            else if (!before.empty()) for (const char* name : {"stamp", "gen", "obj"}) fs::remove_all(work_ / name);
        }
        if (phone::sha1_of_pak(pak) != sha1) {
            fs::remove(pak);
            need_room(rom_->size() + kWorkRoom - std::min(kWorkRoom, used()));
            phone::read_cartridge(*rom_, pak, count);
        }
        write_text(stamp, stamp_);
        return false;
    }

    // Made before, and not yet taken by the app.
    bool is_ready(const Dump& d, const std::string& made_by) const {
        std::error_code none;
        const fs::path stamp = work_ / ("stamp-" + d.id);
        return fs::exists(work_ / ("module-" + d.id), none) && fs::exists(stamp, none) &&
               read_text(stamp) == made_by + d.sha1 + "\n";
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
        const fs::path modules = work_ / "modules", variants = pack_ / "code_variants.tsv";
        xlat::extract_cartridge(*rom_, modules, pack_ / "dsprot.tsv", fs::exists(variants) ? variants : fs::path());
        tell(IE_STEP_TRANSLATE, 200);
        std::string manifest = read_text(pack_ / "manifest.tsv");
        replace_all(manifest, "{modules}", modules.string());
        write_text(work_ / "manifest.tsv", manifest);
        xlat::write_program((work_ / "manifest.tsv").string(), work_ / "gen", /*emit_c=*/true, 0, /*quiet=*/true);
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

    void compile() {
        const fs::path gen = work_ / "gen", obj = work_ / "obj";
        fs::create_directories(obj);
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(gen))
            if (e.path().extension() == ".c") files.push_back(e.path());
        // The largest first: no long file left alone at the end.
        std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
            const auto x = fs::file_size(a), y = fs::file_size(b);
            return x != y ? x > y : a < b;
        });
        const std::vector<std::string> flags = arguments("compile.txt");
        uint64_t all = 0;
        for (const fs::path& f : files) all += fs::file_size(f);

        std::mutex lock;
        std::condition_variable ended;
        std::atomic<size_t> next{0};
        std::atomic<bool> stop{false};
        uint64_t done = 0;
        int running = 0;
        std::string wrong;
        auto worker = [&] {
            for (size_t k; !stop && (k = next++) < files.size();) {
                const std::string in = files[k].string(), out = (obj / files[k].stem()).string() + ".o";
                char said[4096] = "";
                bool good = true;
                std::error_code missing;
                const uint64_t size = fs::file_size(files[k], missing);
                // An object is written whole or not at all (compiler.h): one that is there is good.
                if (fs::file_size(out, missing) == 0 || missing) {
                    std::vector<const char*> args;
                    for (const std::string& f : flags) args.push_back(f.c_str());
                    for (const char* more : {"-c", in.c_str(), "-o", out.c_str()}) args.push_back(more);
                    good = ie_cc_compile(args.data(), int(args.size()), said, sizeof said) == 0;
                }
                std::lock_guard<std::mutex> hold(lock);
                done += size;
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
            const uint64_t now = done;
            hold.unlock();
            tell(IE_STEP_COMPILE, now, all);
            hold.lock();
        }
        if (!wrong.empty()) throw std::runtime_error(wrong);
    }

    void link() {
        tell(IE_STEP_LINK, 0);
        std::vector<std::string> objects;
        for (const auto& e : fs::directory_iterator(work_ / "gen"))
            if (e.path().extension() == ".c") objects.push_back((work_ / "obj" / e.path().stem()).string() + ".o");
        std::sort(objects.begin(), objects.end());
        std::string list;
        uint64_t room = 0;
        for (const std::string& o : objects) {
            list += "\"" + o + "\"\n";
            room += fs::file_size(o);
        }
        for (const auto& e : fs::directory_iterator(pack_)) if (e.path().extension() == ".o") room += e.file_size();
        need_room(room);  // the linker only says that writing failed
        write_text(work_ / "objects.txt", list);
        const std::vector<std::string> args = arguments("link.txt");
        std::vector<const char*> argv;
        for (const std::string& a : args) argv.push_back(a.c_str());
        char said[4096] = "";
        if (ie_cc_link(argv.data(), int(argv.size()), said, sizeof said) != 0) {
            // A damaged object would fail the same way for ever.
            fs::remove_all(work_ / "obj");
            throw std::runtime_error(std::string("link: ") + said);
        }
        tell(IE_STEP_LINK, 1000);
    }

    void finish() {
        tell(IE_STEP_FINISH, 0);
        const fs::path module = work_ / "module.part", ready = work_ / ("module-" + dump_.id);
        fs::remove_all(module);
        fs::remove_all(ready);
        std::string about = read_text(pack_ / ("module-" + dump_.id + ".json"));
        const std::string library = field(about, "library"), pak = field(about, "pak");
        fs::create_directories((module / library).parent_path());
        fs::create_directories((module / pak).parent_path());
        const std::string pak_sum = sha256_of(work_ / "game.pak");
        tell(IE_STEP_FINISH, 700);
        const std::string lib_sum = sha256_of(work_ / "library.so");
        replace_all(about, "{pak_sha256}", pak_sum);
        replace_all(about, "{library_sha256}", lib_sum);
        write_text(module / "module.json", about);
        if (fs::exists(pack_ / "achievements"))
            fs::copy(pack_ / "achievements", module / "game" / "achievements", fs::copy_options::recursive);
        fs::rename(work_ / "library.so", module / library);
        fs::rename(work_ / "game.pak", module / pak);
        // All of it on the disk before the app can see it: it trusts what is there after a power cut.
        ::sync();
        write_text(work_ / ("stamp-" + dump_.id), stamp_);
        fs::rename(module, ready);
        ::sync();
        // The app takes only the module; the rest is this side's. Its end does not depend on this.
        std::error_code gone;
        for (const char* name : {"stamp", "manifest.tsv", "objects.txt", "modules", "gen", "obj"}) fs::remove_all(work_ / name, gone);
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

    // Work under way; never a finished module.
    void clear() {
        for (const char* name : {"stamp", "game.pak", "manifest.tsv", "objects.txt", "modules", "gen", "obj"})
            fs::remove_all(work_ / name);
    }

    uint64_t used() const {
        uint64_t sum = 0;
        for (const char* name : {"modules", "gen", "obj"}) {
            std::error_code none;
            for (fs::directory_iterator it(work_ / name, none), end; !none && it != end; it.increment(none))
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
    fs::path pack_, work_;
    std::unique_ptr<xlat::RomFile> rom_;
    std::vector<Dump> dumps_;
    Dump dump_;
    std::string stamp_;
};

void tell(const std::string& text, char* message, size_t size) {
    if (!message || !size) return;
    const size_t n = std::min(text.size(), size - 1);
    std::memcpy(message, text.data(), n);
    message[n] = 0;
}

}  // namespace

int ie_prepare(const IePrepare* what, char* message, size_t size) {
    tell("", message, size);
    try {
        Preparation(*what).run();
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
